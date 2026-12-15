#pragma once
/*
 * gt6_perf_ctx.h - Lightweight read-only race-context frame-drop telemetry.
 *
 * Tracks the active course, camera view/look direction, cornering intensity
 * (speed, radius, lateral G), and nearby opponent counts (ahead/behind/in-view)
 * with negligible overhead, correlates them with each 1-second [perf] sample,
 * emits [perf-ctx] lines on drops (<58 fps) and periodic checkpoints, and dumps
 * a cross-tabulated [perf-ctx-summary] on exit.
 *
 * Environment:
 *   GT6_PERF_CTX=0   disable
 *   GT6_PERF_CTX=1   default: log on fps < 58 plus every 15s + exit summary
 *   GT6_PERF_CTX=all log every active race second + exit summary
 */

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gt6_perf_ctx_car {
    float x;
    float y;
    float vx;
    float vy;
    int   is_player;
} gt6_perf_ctx_car_t;

void gt6_perf_ctx_note_fs_path(const char* guest_path);
void gt6_perf_ctx_note_sql(const char* sql);
void gt6_perf_ctx_note_track(uint32_t track_key, float length_m, float pos_m);
void gt6_perf_ctx_note_camera(uint32_t kind, int view_idx, int view_cnt, uint32_t look_held);
void gt6_perf_ctx_note_render_cars(const gt6_perf_ctx_car_t* cars, int count);
void gt6_perf_ctx_note_phys_car(uint32_t state_addr, float x, float y, float vx, float vy,
                                float dt, int is_player);
void gt6_perf_ctx_on_perf(double t_sec, double fps, unsigned draws,
                          double busy_ms, double kick_ms, double gpu_ms, double sema_ms);
void gt6_perf_ctx_on_perf_ex(double t_sec, double fps, unsigned draws, unsigned window_flips,
                             double busy_ms, double kick_ms, double idle_ms, double halt_ms,
                             double other_ms, double gpu_ms, double sema_ms,
                             uint64_t halt_spin_hits, uint64_t halt_timeouts);
void gt6_perf_ctx_dump_summary(void);

#ifdef __cplusplus
}
#endif

#ifdef GT6_PERF_CTX_IMPLEMENTATION

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

namespace gt6_perf_ctx_detail {

static SRWLOCK g_lock = SRWLOCK_INIT;
static int g_mode = -1; /* 0 = off, 1 = drops+periodic, 2 = all */
static int g_atexit_done = 0;
static int g_summary_dumped = 0;

static int mode_get(void) {
    int m = __atomic_load_n(&g_mode, __ATOMIC_RELAXED);
    if (m >= 0) return m;
    char e[16] = "";
    const DWORD n = GetEnvironmentVariableA("GT6_PERF_CTX", e, (DWORD)sizeof(e));
    if (n == 0 || n >= sizeof(e) || !e[0]) m = 1;
    else if (e[0] == '0') m = 0;
    else if (e[0] == 'a' || e[0] == 'A' || e[0] == '2') m = 2;
    else m = 1;
    __atomic_store_n(&g_mode, m, __ATOMIC_RELAXED);
    return m;
}

/* Course tracking */
static char     g_course_vfs[64] = "";
static char     g_course_sql[64] = "";
static uint32_t g_track_key = 0;
static float    g_track_len_m = 0.0f;
static float    g_track_pos_m = -1.0f;
static int      g_course_log_count = 0;

/* Camera tracking */
static uint32_t  g_cam_kind = 0xFFFFFFFFu;
static int       g_cam_idx = -1;
static int       g_cam_cnt = 0;
static uint32_t  g_cam_look = 0;
static ULONGLONG g_cam_ms = 0;

/* Render-list car tracking (works in both Private and Public builds) */
struct RenderHist {
    float x, y;
    ULONGLONG ms;
};
static RenderHist g_rhist[16];
static int        g_rhist_n = 0;
static float      g_rfx = 0.0f, g_rfy = 0.0f;
static float      g_rspd_ms = 0.0f;
static float      g_ryaw_rs = 0.0f;
static float      g_rlat_g = 0.0f;
static float      g_rradius_m = 9999.0f;
static int        g_rcars_total = 0;
static int        g_rahead_all = 0, g_rahead_150 = 0, g_rahead_50 = 0;
static int        g_rbehind_all = 0, g_rbehind_150 = 0, g_rbehind_50 = 0;
static int        g_rin_view = 0;
static float      g_rnear_ahead_m = 9999.0f, g_rnear_behind_m = 9999.0f;
static ULONGLONG  g_rcars_ms = 0;

/* Physics-step car tracking (higher fidelity when 0x005C4328 is active) */
struct PhysSlot {
    uint32_t  S;
    float     x, y, vx, vy;
    float     yaw_rs;
    int       is_player;
    ULONGLONG ms;
};
static PhysSlot  g_pslots[32];
static ULONGLONG g_phys_ms = 0;
static uint32_t  g_phys_player_S = 0;

/* Known GT6 1.22 lap length hints (fallback only when no VFS/SQL course label is captured) */
static const char* guess_course_from_length(float len_m) {
    if (len_m < 300.0f) return NULL;
    struct Entry { float m; const char* name; };
    static const Entry tbl[] = {
        { 1921.0f, "~London" },
        { 2045.0f, "~Tsukuba" },
        { 2950.0f, "~AutumnRing" },
        { 3351.0f, "~Monaco" },
        { 3389.0f, "~Madrid" },
        { 3395.0f, "~SSR5" },
        { 3481.0f, "~Rome" },
        { 3601.0f, "~DeepForest" },
        { 3702.0f, "~LagunaSeca" },
        { 3863.0f, "~ApricotHill" },
        { 3908.0f, "~BrandsHatchGP" },
        { 3983.0f, "~TrialMountain" },
        { 4023.0f, "~WillowSprings" },
        { 4192.0f, "~IndyRoad" },
        { 4326.0f, "~RedBullRing" },
        { 4563.0f, "~Fuji" },
        { 4945.0f, "~GrandValley" },
        { 5116.0f, "~TokyoR246" },
        { 5425.0f, "~Ascari" },
        { 5729.0f, "~DaytonaRoad" },
        { 5793.0f, "~Monza" },
        { 5807.0f, "~Suzuka" },
        { 5891.0f, "~SilverstoneGP" },
        { 6213.0f, "~MountPanorama" },
        { 7004.0f, "~Spa" },
        { 7070.0f, "~CapeRing" },
        { 7139.0f, "Spa-Francorchamps" },
        { 13629.0f, "~Sarthe" },
        { 20832.0f, "~Nordschleife" },
        { 23240.0f, "~SSR7" },
        { 25378.0f, "~Nurburgring24h" },
        { 27000.0f, "~Sierra" },
        { 30059.0f, "~SSRX" },
    };
    const char* best = NULL;
    float best_d = 35.0f;
    for (size_t i = 0; i < sizeof(tbl) / sizeof(tbl[0]); ++i) {
        const float d = fabsf(len_m - tbl[i].m);
        if (d < best_d) { best_d = d; best = tbl[i].name; }
    }
    return best;
}

static void format_course_label(char* out, size_t cap) {
    if (g_course_vfs[0]) {
        if (g_track_len_m > 300.0f)
            snprintf(out, cap, "%s(%.0fm)", g_course_vfs, g_track_len_m);
        else
            snprintf(out, cap, "%s", g_course_vfs);
        return;
    }
    if (g_course_sql[0]) {
        if (g_track_len_m > 300.0f)
            snprintf(out, cap, "%s(%.0fm)", g_course_sql, g_track_len_m);
        else
            snprintf(out, cap, "%s", g_course_sql);
        return;
    }
    if (g_track_len_m > 300.0f) {
        const char* hint = guess_course_from_length(g_track_len_m);
        if (hint && g_track_key)
            snprintf(out, cap, "%s#%08X", hint, g_track_key);
        else if (hint)
            snprintf(out, cap, "%s", hint);
        else if (g_track_key)
            snprintf(out, cap, "len:%.0fm#%08X", g_track_len_m, g_track_key);
        else
            snprintf(out, cap, "len:%.0fm", g_track_len_m);
        return;
    }
    snprintf(out, cap, "unknown");
}

enum CamCat {
    CAM_UNKNOWN = 0,
    CAM_BUMPER,
    CAM_COCKPIT,
    CAM_HOOD,
    CAM_CHASE,
    CAM_PRE_GRID,
    CAM_ROLLING_CINE,
    CAM_REPLAY_TV,
    CAM_OTHER,
    CAM_COUNT
};

static const char* cam_cat_name(int c) {
    switch (c) {
    case CAM_BUMPER:       return "bumper";
    case CAM_COCKPIT:      return "cockpit";
    case CAM_HOOD:         return "hood";
    case CAM_CHASE:        return "chase";
    case CAM_PRE_GRID:     return "pre_grid";
    case CAM_ROLLING_CINE: return "rolling_cine";
    case CAM_REPLAY_TV:    return "replay_tv";
    case CAM_OTHER:        return "other";
    default:               return "unknown";
    }
}

static int classify_camera(uint32_t kind, int idx, int cnt) {
    if (kind == 0xFFFFFFFFu) return CAM_UNKNOWN;
    if (kind == 0u) {
        if (cnt == 4) {
            if (idx == 0) return CAM_BUMPER;
            if (idx == 1) return CAM_COCKPIT;
            if (idx == 2) return CAM_HOOD;
            if (idx == 3) return CAM_CHASE;
        } else if (cnt == 3) {
            if (idx == 0) return CAM_BUMPER;
            if (idx == 1) return CAM_HOOD;
            if (idx == 2) return CAM_CHASE;
        } else if (cnt == 2) {
            if (idx == 0) return CAM_BUMPER;
            if (idx == 1) return CAM_CHASE;
        }
        return CAM_OTHER;
    }
    if (kind == 4u) return CAM_PRE_GRID;
    if (kind == 5u) return CAM_ROLLING_CINE;
    if (kind == 13u) return CAM_REPLAY_TV;
    return CAM_OTHER;
}

enum CornerCat {
    CORNER_STOP = 0,
    CORNER_STR,
    CORNER_MILD,
    CORNER_TIGHT,
    CORNER_HAIRPIN,
    CORNER_COUNT
};

static const char* corner_cat_name(int c) {
    switch (c) {
    case CORNER_STOP:    return "STOP";
    case CORNER_STR:     return "STR";
    case CORNER_MILD:    return "MILD";
    case CORNER_TIGHT:   return "TIGHT";
    case CORNER_HAIRPIN: return "HAIRPIN";
    default:             return "UNK";
    }
}

static int classify_corner(float spd_kmh, float radius_m, float lat_g) {
    if (spd_kmh < 15.0f) return CORNER_STOP;
    if (radius_m < 45.0f || lat_g >= 1.60f) return CORNER_HAIRPIN;
    if (radius_m < 110.0f || lat_g >= 1.00f) return CORNER_TIGHT;
    if (radius_m < 260.0f || lat_g >= 0.40f) return CORNER_MILD;
    return CORNER_STR;
}

static int car_bucket4(int n) {
    if (n <= 0) return 0;
    if (n <= 2) return 1;
    if (n <= 5) return 2;
    return 3;
}
static const char* car_bucket4_name(int b) {
    static const char* const names[4] = { "0", "1-2", "3-5", "6+" };
    return names[(b >= 0 && b < 4) ? b : 0];
}

static int car_bucket3(int n) {
    if (n <= 0) return 0;
    if (n <= 3) return 1;
    return 2;
}
static const char* car_bucket3_name(int b) {
    static const char* const names[3] = { "0", "1-3", "4+" };
    return names[(b >= 0 && b < 3) ? b : 0];
}

struct Agg {
    uint32_t n;
    uint32_t drops58;
    uint32_t drops50;
    double   sum_fps;
    double   min_fps;
    double   sum_draws;
    double   sum_busy_f;
    double   sum_kick_f;
    double   sum_idle_f;
    double   sum_halt_f;
    double   sum_other_f;
    double   sum_gpu_f;
    uint64_t sum_halt_spins;
    uint64_t sum_halt_to;
};

static void agg_add(Agg& a, double fps, unsigned draws, double busy_f, double kick_f,
                    double idle_f, double halt_f, double other_f, double gpu_f,
                    uint64_t halt_spins, uint64_t halt_to) {
    if (a.n == 0 || fps < a.min_fps) a.min_fps = fps;
    ++a.n;
    if (fps < 58.0) ++a.drops58;
    if (fps < 50.0) ++a.drops50;
    a.sum_fps        += fps;
    a.sum_draws      += (double)draws;
    a.sum_busy_f     += busy_f;
    a.sum_kick_f     += kick_f;
    a.sum_idle_f     += idle_f;
    a.sum_halt_f     += halt_f;
    a.sum_other_f    += other_f;
    a.sum_gpu_f      += gpu_f;
    a.sum_halt_spins += halt_spins;
    a.sum_halt_to    += halt_to;
}

struct CourseAgg {
    char label[64];
    Agg  agg;
};

struct WorstDrop {
    double   t_sec;
    double   fps;
    unsigned draws;
    double   busy_f, kick_f, idle_f, halt_f, gpu_f;
    char     course[48];
    int      cam_cat;
    int      look_back;
    int      corner_cat;
    float    spd_kmh, radius_m, lat_g;
    int      cars_total, ahead_150, behind_150, in_view;
};

static Agg       g_total_agg = {};
static CourseAgg g_course_aggs[16] = {};
static int       g_course_agg_n = 0;
static Agg       g_cam_aggs[CAM_COUNT] = {};
static Agg       g_lookback_agg = {};
static Agg       g_corner_aggs[CORNER_COUNT] = {};
static Agg       g_ahead_aggs[4] = {};
static Agg       g_behind_aggs[4] = {};
static Agg       g_view_aggs[4] = {};
/* Cross-table: [cam_cat][is_corner: 0=STR,1=CORNER][ahead_bucket3: 0,1-3,4+][behind_bucket3: 0,1-3,4+] */
static Agg       g_cross_aggs[CAM_COUNT][2][3][3] = {};
static WorstDrop g_worst[8] = {};
static int       g_worst_n = 0;
static uint32_t  g_active_secs = 0;

static void record_course_agg(const char* label, double fps, unsigned draws,
                              double busy_f, double kick_f, double idle_f, double halt_f,
                              double other_f, double gpu_f, uint64_t halt_spins, uint64_t halt_to) {
    for (int i = 0; i < g_course_agg_n; ++i) {
        if (strcmp(g_course_aggs[i].label, label) == 0) {
            agg_add(g_course_aggs[i].agg, fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spins, halt_to);
            return;
        }
    }
    if (g_course_agg_n < 16) {
        CourseAgg& c = g_course_aggs[g_course_agg_n++];
        snprintf(c.label, sizeof(c.label), "%s", label);
        c.agg = {};
        agg_add(c.agg, fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spins, halt_to);
    }
}

static void record_worst(const WorstDrop& w) {
    if (g_worst_n < 8) {
        g_worst[g_worst_n++] = w;
    } else {
        int hi = 0;
        for (int i = 1; i < 8; ++i)
            if (g_worst[i].fps > g_worst[hi].fps) hi = i;
        if (w.fps < g_worst[hi].fps) g_worst[hi] = w;
    }
}

static bool extract_crs_slug(const char* path, char* out, size_t cap) {
    if (!path || !*path) return false;
    const char* p = path;
    const char* hit = NULL;
    for (; *p; ++p) {
        if ((p[0] == 'c' || p[0] == 'C') &&
            (p[1] == 'r' || p[1] == 'R') &&
            (p[2] == 's' || p[2] == 'S') &&
            (p[3] == '/' || p[3] == '\\')) {
            if (p == path || p[-1] == '/' || p[-1] == '\\' || p[-1] == ':') {
                hit = p + 4;
                break;
            }
        }
    }
    if (!hit || !*hit) return false;
    size_t n = 0;
    while (hit[n] && hit[n] != '/' && hit[n] != '\\' && hit[n] != '.' && n + 1 < cap) {
        const unsigned char ch = (unsigned char)hit[n];
        if (!isalnum(ch) && ch != '_' && ch != '-') break;
        out[n] = (char)ch;
        ++n;
    }
    out[n] = '\0';
    if (n < 2) return false;
    if (_stricmp(out, "fireworks") == 0 || _stricmp(out, "common") == 0) return false;
    return true;
}

static const char* find_ci(const char* hay, const char* needle) {
    if (!hay || !needle || !*needle) return NULL;
    const size_t nlen = strlen(needle);
    for (const char* p = hay; *p; ++p) {
        size_t k = 0;
        while (k < nlen && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)needle[k])) ++k;
        if (k == nlen) return p;
    }
    return NULL;
}

struct LiveSnapshot {
    int   have_cars;
    int   total;
    int   ahead_all, ahead_150, ahead_50;
    int   behind_all, behind_150, behind_50;
    int   in_view;
    float near_ahead_m, near_behind_m;
    float spd_kmh, radius_m, lat_g;
};

static LiveSnapshot compute_live_cars_locked(ULONGLONG now, int look_back) {
    LiveSnapshot s = {};
    s.near_ahead_m = 9999.0f;
    s.near_behind_m = 9999.0f;

    /* Prefer fresh physics snapshot (available on Private build); fall back to render-list cars (both builds) */
    if (g_phys_ms && (now - g_phys_ms) <= 600 && g_phys_player_S != 0) {
        const PhysSlot* me = NULL;
        for (int i = 0; i < 32; ++i) {
            if (g_pslots[i].S == g_phys_player_S && (now - g_pslots[i].ms) <= 600) {
                me = &g_pslots[i];
                break;
            }
        }
        if (me) {
            const float spd_ms = hypotf(me->vx, me->vy);
            float fx = 0.0f, fy = 0.0f;
            if (spd_ms > 1.0f) { fx = me->vx / spd_ms; fy = me->vy / spd_ms; }
            else { fx = g_rfx; fy = g_rfy; }
            const float rx = -fy, ry = fx;
            const int have_dir = (fx != 0.0f || fy != 0.0f);
            s.have_cars = 1;
            s.spd_kmh = spd_ms * 3.6f;
            const float aw = fabsf(me->yaw_rs);
            s.lat_g = spd_ms * aw / 9.80665f;
            s.radius_m = (aw > 0.015f && spd_ms > 4.0f) ? (spd_ms / aw) : 9999.0f;
            int total = 0;
            for (int i = 0; i < 32; ++i) {
                const PhysSlot& o = g_pslots[i];
                if (!o.S || (now - o.ms) > 600) continue;
                ++total;
                if (o.S == me->S || !have_dir) continue;
                const float dx = o.x - me->x, dy = o.y - me->y;
                const float lon = dx * fx + dy * fy;
                const float lat = dx * rx + dy * ry;
                if (lon >= 0.0f) {
                    ++s.ahead_all;
                    if (lon <= 150.0f) ++s.ahead_150;
                    if (lon <= 50.0f)  ++s.ahead_50;
                    if (lon < s.near_ahead_m) s.near_ahead_m = lon;
                } else {
                    const float blon = -lon;
                    ++s.behind_all;
                    if (blon <= 150.0f) ++s.behind_150;
                    if (blon <= 50.0f)  ++s.behind_50;
                    if (blon < s.near_behind_m) s.near_behind_m = blon;
                }
                const float view_lon = look_back ? -lon : lon;
                if (view_lon > 0.5f && view_lon <= 180.0f && fabsf(lat) <= 0.75f * view_lon + 12.0f)
                    ++s.in_view;
            }
            s.total = total;
            return s;
        }
    }

    if (g_rcars_ms && (now - g_rcars_ms) <= 800) {
        s.have_cars = 1;
        s.total = g_rcars_total;
        s.ahead_all = g_rahead_all;
        s.ahead_150 = g_rahead_150;
        s.ahead_50  = g_rahead_50;
        s.behind_all = g_rbehind_all;
        s.behind_150 = g_rbehind_150;
        s.behind_50  = g_rbehind_50;
        s.in_view = g_rin_view;
        s.near_ahead_m = g_rnear_ahead_m;
        s.near_behind_m = g_rnear_behind_m;
        s.spd_kmh = g_rspd_ms * 3.6f;
        s.radius_m = g_rradius_m;
        s.lat_g = g_rlat_g;
    }
    return s;
}

static void print_agg_row(const char* tag, const char* label, const Agg& a) {
    if (a.n == 0) return;
    fprintf(stderr,
            "[perf-ctx-summary] %-8s %-24s sec=%3u drop<58=%3u (<50=%2u) | avg=%5.2f min=%5.2f fps | "
            "draws=%5.0f busy=%4.1f kick=%4.1f(i=%4.1f,h=%3.1f,o=%3.1f) gpu=%3.1f ms/f\n",
            tag, label, a.n, a.drops58, a.drops50,
            a.sum_fps / (double)a.n, a.min_fps,
            a.sum_draws / (double)a.n,
            a.sum_busy_f / (double)a.n,
            a.sum_kick_f / (double)a.n,
            a.sum_idle_f / (double)a.n,
            a.sum_halt_f / (double)a.n,
            a.sum_other_f / (double)a.n,
            a.sum_gpu_f / (double)a.n);
}

static void atexit_summary(void) {
    gt6_perf_ctx_dump_summary();
}

} /* namespace gt6_perf_ctx_detail */

extern "C" void gt6_perf_ctx_note_fs_path(const char* guest_path) {
    using namespace gt6_perf_ctx_detail;
    if (!mode_get() || !guest_path) return;
    char slug[64];
    if (!extract_crs_slug(guest_path, slug, sizeof(slug))) return;
    char formatted[72];
    snprintf(formatted, sizeof(formatted), "crs/%s", slug);
    AcquireSRWLockExclusive(&g_lock);
    if (strcmp(g_course_vfs, formatted) != 0) {
        snprintf(g_course_vfs, sizeof(g_course_vfs), "%s", formatted);
        if (g_course_log_count < 32) {
            ++g_course_log_count;
            fprintf(stderr, "[perf-ctx-course] vfs=\"%s\" (from %s)\n", g_course_vfs, guest_path);
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

extern "C" void gt6_perf_ctx_note_sql(const char* sql) {
    using namespace gt6_perf_ctx_detail;
    if (!mode_get() || !sql || !*sql) return;
    const char* hit = find_ci(sql, "COURSE");
    if (!hit) return;
    /* Only care about queries reading course metadata/selection */
    if (!find_ci(sql, "FROM") && !find_ci(sql, "WHERE")) return;
    char extracted[64] = "";
    const char* q = find_ci(sql, "TITLE='");
    if (!q) q = find_ci(sql, "Label='");
    if (!q) q = find_ci(sql, "Code='");
    if (q) {
        const char* s = strchr(q, '\'');
        if (s) {
            ++s;
            size_t n = 0;
            while (s[n] && s[n] != '\'' && n + 1 < sizeof(extracted)) {
                extracted[n] = (char)(isprint((unsigned char)s[n]) ? s[n] : '_');
                ++n;
            }
            extracted[n] = '\0';
        }
    } else {
        const char* idp = find_ci(sql, "ID=");
        if (!idp) idp = find_ci(sql, "CourseCode=");
        if (idp) {
            const char* eq = strchr(idp, '=');
            if (eq) {
                ++eq;
                while (*eq == ' ') ++eq;
                if (isdigit((unsigned char)*eq)) {
                    char num[24] = "";
                    size_t n = 0;
                    while (isdigit((unsigned char)eq[n]) && n + 1 < sizeof(num)) { num[n] = eq[n]; ++n; }
                    num[n] = '\0';
                    snprintf(extracted, sizeof(extracted), "course_id:%s", num);
                }
            }
        }
    }
    AcquireSRWLockExclusive(&g_lock);
    if (extracted[0] && strcmp(g_course_sql, extracted) != 0) {
        snprintf(g_course_sql, sizeof(g_course_sql), "%s", extracted);
        if (g_course_log_count < 32) {
            ++g_course_log_count;
            fprintf(stderr, "[perf-ctx-course] sql=\"%s\"\n", g_course_sql);
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

extern "C" void gt6_perf_ctx_note_track(uint32_t track_key, float length_m, float pos_m) {
    using namespace gt6_perf_ctx_detail;
    if (!mode_get()) return;
    AcquireSRWLockExclusive(&g_lock);
    if (track_key) g_track_key = track_key;
    if (length_m > 300.0f && length_m < 80000.0f) {
        const int changed = fabsf(g_track_len_m - length_m) > 10.0f;
        g_track_len_m = length_m;
        if (changed && g_course_log_count < 32) {
            ++g_course_log_count;
            char lbl[64];
            format_course_label(lbl, sizeof(lbl));
            fprintf(stderr, "[perf-ctx-course] track=\"%s\" len=%.0fm key=%08X\n", lbl, length_m, g_track_key);
        }
    }
    if (pos_m >= 0.0f && pos_m < 100000.0f) g_track_pos_m = pos_m;
    ReleaseSRWLockExclusive(&g_lock);
}

extern "C" void gt6_perf_ctx_note_camera(uint32_t kind, int view_idx, int view_cnt, uint32_t look_held) {
    using namespace gt6_perf_ctx_detail;
    if (!mode_get()) return;
    const ULONGLONG now = GetTickCount64();
    AcquireSRWLockExclusive(&g_lock);
    g_cam_kind = kind;
    g_cam_idx = view_idx;
    g_cam_cnt = view_cnt;
    g_cam_look = look_held;
    g_cam_ms = now;
    ReleaseSRWLockExclusive(&g_lock);
}

extern "C" void gt6_perf_ctx_note_render_cars(const gt6_perf_ctx_car_t* cars, int count) {
    using namespace gt6_perf_ctx_detail;
    if (!mode_get() || !cars || count <= 0) return;
    int pi = -1;
    for (int i = 0; i < count; ++i) {
        if (cars[i].is_player) { pi = i; break; }
    }
    if (pi < 0) return;
    const float px = cars[pi].x, py = cars[pi].y;
    if (!isfinite(px) || !isfinite(py)) return;
    const ULONGLONG now = GetTickCount64();

    AcquireSRWLockExclusive(&g_lock);
    g_rhist[g_rhist_n & 15] = RenderHist{ px, py, now };
    ++g_rhist_n;
    for (int k = 1; k < 16 && k < g_rhist_n; ++k) {
        const RenderHist& prev = g_rhist[(g_rhist_n - 1 - k) & 15];
        const ULONGLONG dms = now - prev.ms;
        if (dms >= 150 && dms <= 1500) {
            const float dx = px - prev.x, dy = py - prev.y;
            const float dist = hypotf(dx, dy);
            const float dt = (float)dms * 0.001f;
            const float spd = dist / dt;
            if (spd < 200.0f) {
                g_rspd_ms = spd;
                if (dist > 0.4f) {
                    const float nfx = dx / dist, nfy = dy / dist;
                    if (g_rfx != 0.0f || g_rfy != 0.0f) {
                        const float cross = g_rfx * nfy - g_rfy * nfx;
                        const float dot   = g_rfx * nfx + g_rfy * nfy;
                        const float ang   = atan2f(cross, dot);
                        const float w     = ang / dt;
                        if (isfinite(w) && fabsf(w) < 3.5f)
                            g_ryaw_rs += 0.30f * (w - g_ryaw_rs);
                    }
                    g_rfx = nfx; g_rfy = nfy;
                }
                const float aw = fabsf(g_ryaw_rs);
                g_rlat_g = spd * aw / 9.80665f;
                g_rradius_m = (aw > 0.015f && spd > 4.0f) ? (spd / aw) : 9999.0f;
            }
            break;
        }
    }

    const int look_back = (g_cam_look & 6u) != 0u;
    const float fx = g_rfx, fy = g_rfy, rx = -fy, ry = fx;
    const int have_dir = (fx != 0.0f || fy != 0.0f);
    int a_all = 0, a_150 = 0, a_50 = 0;
    int b_all = 0, b_150 = 0, b_50 = 0;
    int inv = 0;
    float na = 9999.0f, nb = 9999.0f;

    for (int i = 0; i < count; ++i) {
        if (i == pi || !have_dir) continue;
        if (!isfinite(cars[i].x) || !isfinite(cars[i].y)) continue;
        const float dx = cars[i].x - px, dy = cars[i].y - py;
        const float lon = dx * fx + dy * fy;
        const float lat = dx * rx + dy * ry;
        if (lon >= 0.0f) {
            ++a_all;
            if (lon <= 150.0f) ++a_150;
            if (lon <= 50.0f)  ++a_50;
            if (lon < na) na = lon;
        } else {
            const float blon = -lon;
            ++b_all;
            if (blon <= 150.0f) ++b_150;
            if (blon <= 50.0f)  ++b_50;
            if (blon < nb) nb = blon;
        }
        const float vlon = look_back ? -lon : lon;
        if (vlon > 0.5f && vlon <= 180.0f && fabsf(lat) <= 0.75f * vlon + 12.0f)
            ++inv;
    }

    g_rcars_total = count;
    g_rahead_all = a_all;   g_rahead_150 = a_150;   g_rahead_50 = a_50;
    g_rbehind_all = b_all;  g_rbehind_150 = b_150;  g_rbehind_50 = b_50;
    g_rin_view = inv;
    g_rnear_ahead_m = na;   g_rnear_behind_m = nb;
    g_rcars_ms = now;
    ReleaseSRWLockExclusive(&g_lock);
}

extern "C" void gt6_perf_ctx_note_phys_car(uint32_t state_addr, float x, float y,
                                           float vx, float vy, float dt, int is_player) {
    using namespace gt6_perf_ctx_detail;
    if (!mode_get() || !state_addr) return;
    if (!isfinite(x) || !isfinite(y) || !isfinite(vx) || !isfinite(vy)) return;
    const ULONGLONG now = GetTickCount64();

    AcquireSRWLockExclusive(&g_lock);
    PhysSlot* slot = NULL;
    PhysSlot* oldest = &g_pslots[0];
    for (int i = 0; i < 32; ++i) {
        if (g_pslots[i].S == state_addr) { slot = &g_pslots[i]; break; }
        if (g_pslots[i].ms < oldest->ms) oldest = &g_pslots[i];
    }
    if (!slot) {
        slot = oldest;
        slot->yaw_rs = 0.0f;
    } else if (dt > 0.002f && dt < 0.05f) {
        const float q = vx * vx + vy * vy;
        if (q > 9.0f) {
            const float w = (slot->vx * vy - slot->vy * vx) / (q * dt);
            if (isfinite(w) && fabsf(w) < 3.5f)
                slot->yaw_rs += 0.25f * (w - slot->yaw_rs);
        } else {
            slot->yaw_rs = 0.0f;
        }
    }
    slot->S = state_addr;
    slot->x = x; slot->y = y; slot->vx = vx; slot->vy = vy;
    slot->is_player = is_player;
    slot->ms = now;
    g_phys_ms = now;
    if (is_player) g_phys_player_S = state_addr;
    ReleaseSRWLockExclusive(&g_lock);
}

extern "C" void gt6_perf_ctx_on_perf_ex(double t_sec, double fps, unsigned draws, unsigned window_flips,
                                        double busy_ms, double kick_ms, double idle_ms, double halt_ms,
                                        double other_ms, double gpu_ms, double sema_ms,
                                        uint64_t halt_spin_hits, uint64_t halt_timeouts) {
    using namespace gt6_perf_ctx_detail;
    const int m = mode_get();
    if (!m) return;
    if (!g_atexit_done) {
        g_atexit_done = 1;
        atexit(atexit_summary);
    }
    if (draws < 100u || fps <= 0.5) return;

    const ULONGLONG now = GetTickCount64();
    const double denom = (window_flips > 0u) ? (double)window_flips : fps;
    const double busy_f  = busy_ms  / denom;
    const double kick_f  = kick_ms  / denom;
    const double idle_f  = idle_ms  / denom;
    const double halt_f  = halt_ms  / denom;
    const double other_f = other_ms / denom;
    const double gpu_f   = gpu_ms   / denom;

    AcquireSRWLockExclusive(&g_lock);
    const int cam_fresh = g_cam_ms && (now - g_cam_ms) <= 1500;
    const uint32_t ckind = cam_fresh ? g_cam_kind : 0xFFFFFFFFu;
    const int cidx = cam_fresh ? g_cam_idx : -1;
    const int ccnt = cam_fresh ? g_cam_cnt : 0;
    const uint32_t clook = cam_fresh ? g_cam_look : 0u;
    const int look_back = (clook & 6u) != 0u;
    const int cam_cat = classify_camera(ckind, cidx, ccnt);

    const LiveSnapshot ls = compute_live_cars_locked(now, look_back);
    const int corner_cat = ls.have_cars
        ? classify_corner(ls.spd_kmh, ls.radius_m, ls.lat_g)
        : CORNER_STOP;

    char course_lbl[64];
    format_course_label(course_lbl, sizeof(course_lbl));
    const float pos_m = g_track_pos_m;
    const float len_m = g_track_len_m;

    ++g_active_secs;
    agg_add(g_total_agg, fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);
    record_course_agg(course_lbl, fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);
    agg_add(g_cam_aggs[cam_cat], fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);
    if (look_back) agg_add(g_lookback_agg, fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);

    if (ls.have_cars) {
        agg_add(g_corner_aggs[corner_cat], fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);
        agg_add(g_ahead_aggs[car_bucket4(ls.ahead_150)], fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);
        agg_add(g_behind_aggs[car_bucket4(ls.behind_150)], fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);
        agg_add(g_view_aggs[car_bucket4(ls.in_view)], fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);
        const int is_corner = (corner_cat >= CORNER_MILD) ? 1 : 0;
        const int ab3 = car_bucket3(ls.ahead_150);
        const int bb3 = car_bucket3(ls.behind_150);
        agg_add(g_cross_aggs[cam_cat][is_corner][ab3][bb3], fps, draws, busy_f, kick_f, idle_f, halt_f, other_f, gpu_f, halt_spin_hits, halt_timeouts);
    }

    if (fps < 58.0) {
        WorstDrop w = {};
        w.t_sec = t_sec; w.fps = fps; w.draws = draws;
        w.busy_f = busy_f; w.kick_f = kick_f; w.idle_f = idle_f; w.halt_f = halt_f; w.gpu_f = gpu_f;
        snprintf(w.course, sizeof(w.course), "%s", course_lbl);
        w.cam_cat = cam_cat; w.look_back = look_back;
        w.corner_cat = corner_cat;
        w.spd_kmh = ls.spd_kmh; w.radius_m = ls.radius_m; w.lat_g = ls.lat_g;
        w.cars_total = ls.total; w.ahead_150 = ls.ahead_150;
        w.behind_150 = ls.behind_150; w.in_view = ls.in_view;
        record_worst(w);
    }

    const int should_print = (m >= 2) || (fps < 58.0) || ((g_active_secs % 15u) == 0u);
    ReleaseSRWLockExclusive(&g_lock);

    if (!should_print) return;

    const char* look_s = (clook & 6u) ? "back" : (clook & 8u) ? "left" : (clook & 0x10u) ? "right" : "fwd";
    char pos_buf[32] = "";
    if (pos_m >= 0.0f && len_m > 300.0f)
        snprintf(pos_buf, sizeof(pos_buf), " pos=%.0f/%.0fm", pos_m, len_m);
    else if (len_m > 300.0f)
        snprintf(pos_buf, sizeof(pos_buf), " len=%.0fm", len_m);

    if (ls.have_cars) {
        char rad_buf[24];
        if (ls.radius_m < 999.0f) snprintf(rad_buf, sizeof(rad_buf), "R=%.0fm,", ls.radius_m);
        else snprintf(rad_buf, sizeof(rad_buf), "R=inf,");
        fprintf(stderr,
                "[perf-ctx] t=%.1f course=%s%s | cam=%s(%u:%d/%d,%s) | spd=%.0fkmh %s(%s%.2fg) | "
                "cars=%d ahead=%d(50m:%d,150m:%d) behind=%d(50m:%d,150m:%d) view=%d | "
                "fps=%.2f draws=%u busy=%.1f kick=%.1f(i=%.1f,h=%.1f/%llu:%llu,o=%.1f) gpu=%.1f sema=%.0fms\n",
                t_sec, course_lbl, pos_buf,
                cam_cat_name(cam_cat), ckind == 0xFFFFFFFFu ? 99u : ckind, cidx, ccnt, look_s,
                ls.spd_kmh, corner_cat_name(corner_cat), rad_buf, ls.lat_g,
                ls.total, ls.ahead_all, ls.ahead_50, ls.ahead_150,
                ls.behind_all, ls.behind_50, ls.behind_150, ls.in_view,
                fps, draws, busy_f, kick_f, idle_f, halt_f,
                (unsigned long long)halt_spin_hits, (unsigned long long)halt_timeouts,
                other_f, gpu_f, sema_ms);
    } else {
        fprintf(stderr,
                "[perf-ctx] t=%.1f course=%s%s | cam=%s(%u:%d/%d,%s) | cars=n/a | "
                "fps=%.2f draws=%u busy=%.1f kick=%.1f(i=%.1f,h=%.1f/%llu:%llu,o=%.1f) gpu=%.1f sema=%.0fms\n",
                t_sec, course_lbl, pos_buf,
                cam_cat_name(cam_cat), ckind == 0xFFFFFFFFu ? 99u : ckind, cidx, ccnt, look_s,
                fps, draws, busy_f, kick_f, idle_f, halt_f,
                (unsigned long long)halt_spin_hits, (unsigned long long)halt_timeouts,
                other_f, gpu_f, sema_ms);
    }
}

extern "C" void gt6_perf_ctx_on_perf(double t_sec, double fps, unsigned draws,
                                     double busy_ms, double kick_ms, double gpu_ms, double sema_ms) {
    gt6_perf_ctx_on_perf_ex(t_sec, fps, draws, 0u, busy_ms, kick_ms, kick_ms, 0.0, 0.0, gpu_ms, sema_ms, 0u, 0u);
}

extern "C" void gt6_perf_ctx_dump_summary(void) {
    using namespace gt6_perf_ctx_detail;
    if (!mode_get()) return;
    AcquireSRWLockExclusive(&g_lock);
    if (g_summary_dumped || g_total_agg.n == 0) {
        ReleaseSRWLockExclusive(&g_lock);
        return;
    }
    g_summary_dumped = 1;

    fprintf(stderr, "\n=== [perf-ctx-summary] GT6 Race-Context Frame Drop Breakdown ===\n");
    print_agg_row("TOTAL", "all_active", g_total_agg);

    for (int i = 0; i < g_course_agg_n; ++i)
        print_agg_row("COURSE", g_course_aggs[i].label, g_course_aggs[i].agg);

    for (int c = 0; c < CAM_COUNT; ++c)
        print_agg_row("CAMERA", cam_cat_name(c), g_cam_aggs[c]);
    if (g_lookback_agg.n > 0)
        print_agg_row("CAMERA", "look_back", g_lookback_agg);

    for (int k = 0; k < CORNER_COUNT; ++k)
        print_agg_row("CORNER", corner_cat_name(k), g_corner_aggs[k]);

    for (int b = 0; b < 4; ++b)
        print_agg_row("AHEAD150", car_bucket4_name(b), g_ahead_aggs[b]);
    for (int b = 0; b < 4; ++b)
        print_agg_row("BEHIND150", car_bucket4_name(b), g_behind_aggs[b]);
    for (int b = 0; b < 4; ++b)
        print_agg_row("IN_VIEW", car_bucket4_name(b), g_view_aggs[b]);

    fprintf(stderr, "--- [perf-ctx-summary] Cross: Camera x (STR/CORNER) x Ahead(<=150m) x Behind(<=150m) ---\n");
    for (int c = 0; c < CAM_COUNT; ++c) {
        for (int cr = 0; cr < 2; ++cr) {
            for (int ab = 0; ab < 3; ++ab) {
                for (int bb = 0; bb < 3; ++bb) {
                    const Agg& a = g_cross_aggs[c][cr][ab][bb];
                    if (a.n == 0) continue;
                    char key[64];
                    snprintf(key, sizeof(key), "%s|%s|A:%s|B:%s",
                             cam_cat_name(c), cr ? "CORN" : "STR",
                             car_bucket3_name(ab), car_bucket3_name(bb));
                    print_agg_row("CROSS", key, a);
                }
            }
        }
    }

    if (g_worst_n > 0) {
        /* Sort worst ascending by FPS */
        for (int i = 0; i < g_worst_n; ++i) {
            for (int j = i + 1; j < g_worst_n; ++j) {
                if (g_worst[j].fps < g_worst[i].fps) {
                    WorstDrop tmp = g_worst[i];
                    g_worst[i] = g_worst[j];
                    g_worst[j] = tmp;
                }
            }
        }
        fprintf(stderr, "--- [perf-ctx-summary] Top %d Worst Frame-Drop Seconds ---\n", g_worst_n);
        for (int i = 0; i < g_worst_n; ++i) {
            const WorstDrop& w = g_worst[i];
            fprintf(stderr,
                    "[perf-ctx-worst] #%d t=%.1f fps=%5.2f draws=%5u busy=%4.1f kick=%4.1f(i=%4.1f,h=%3.1f) gpu=%3.1f ms/f | "
                    "course=%s cam=%s%s %s(%.0fkmh,R=%.0fm,%.1fg) cars=%d A150=%d B150=%d view=%d\n",
                    i + 1, w.t_sec, w.fps, w.draws, w.busy_f, w.kick_f, w.idle_f, w.halt_f, w.gpu_f,
                    w.course, cam_cat_name(w.cam_cat), w.look_back ? "+back" : "",
                    corner_cat_name(w.corner_cat), w.spd_kmh,
                    w.radius_m < 999.0f ? w.radius_m : 999.0f, w.lat_g,
                    w.cars_total, w.ahead_150, w.behind_150, w.in_view);
        }
    }
    if (g_total_agg.sum_halt_spins || g_total_agg.sum_halt_to) {
        fprintf(stderr, "[perf-ctx-summary] HALT_WAKE total_spin_hits=%llu total_timeouts=%llu\n",
                (unsigned long long)g_total_agg.sum_halt_spins,
                (unsigned long long)g_total_agg.sum_halt_to);
    }
    fprintf(stderr, "=== [perf-ctx-summary] end ===\n");
    fflush(stderr);
    ReleaseSRWLockExclusive(&g_lock);
}

#endif /* GT6_PERF_CTX_IMPLEMENTATION */
