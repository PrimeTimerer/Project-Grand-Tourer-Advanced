// gt6_menu.h - the in-game menu (F2): credit lock, career and licence unlock, PP lock, and the menu's own settings.
//
// Two halves:
//   gt6_menu_engine.cpp  the menu's engine on a thread of the game: a client of the game bridge (gt6_trainer.cpp) -
//                        its control pages and the heartbeat at P+0x44.
//   gt6_menu_ui.cpp      the F2 menu (Dear ImGui on the live renderer) that edits the settings below.
// The settings (one mutex) are the menu's; the engine copies them at the start of a tick and publishes a Status.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// [GT6 0087] The menu's language (2026-11-22: the port goes public - everything in English). Every Korean
// text of the menu stands in T_("..."): the Korean as written, or - while the language is English - its English out
// of gt6_menu_l10n.inc (made by tools\l10n; a text that is not in the table stays Korean). Settings key "MenuLang":
// 0 = by Windows' display language (Korean on a Korean Windows, English everywhere else), 1 = Korean, 2 = English.
// The language is fixed for a run of the game when the first text is asked for - tables of texts are made before the
// settings are loaded -, read from the settings file as it stands on the disk; a change holds from the next start.
const char* gt6_tr(const char* ko);
bool gt6_tr_english();
#define T_(s) gt6_tr(s)

namespace gt6menu {

struct PPProfile {
    int garageId = 0, carCode = 0;
    std::string label;
    float lockedPP = 0;
    bool enabled = true;
    float realPPWhenSaved = 0;
    std::string saved;
};


// The menu's settings, kept in GT6Menu.settings.json beside the game.
struct Settings {
    long long creditsLockValue = 48144100;
    bool creditsLock = false;
    bool unlockCareer = false;
    bool noBodyDeform = false;     // [GT6 0278] My-car visual body deformation / scratch / bumper protection (shared Private & Public; flag 0x40 at P)
    std::vector<PPProfile> ppProfiles;
    // the menu's own
    bool master = true;            // the built-in trainer as a whole (off = the game runs as without a trainer)
    bool padBlock = true;          // while the menu is open the game gets a neutral pad
    bool mousePointer = true;      // [GT6 0279] PC mouse drives GT6's menu arrow (Private & Public, live)
    float uiScale = 1.0f;
    bool fullHd = false;           // the game's own 1080p mode from the next start on (main.cpp reads the file before the game boots)
    int realRes = 0;               // [GT6 0102] with fullHd: the game's 1440x1080 buffers drawn on the host at 0 = 1440x1080 (stretched,
                                   // as before), 1 = 1920x1080, 2 = 2560x1440, 3 = 3840x2160 - a real resolution (from the next start)
    bool mirrorHalf = false;       // [GT6 0265] the bumper view's rear-view mirror scene drawn every other frame (from the next start; main.cpp -> GT6_MIRROR_HALF)
    int smoothLod = 1;             // [GT6 0277] Car tessellation (SmoothMesh LOD): 3 = Max FPS (Coarse / pre-#73 fast), 0 = Auto (FPS), 1 = Showroom Full (default), 2 = Always Full (live)
    int shadowScale = 0;           // [GT6 0280] Live shadow quality scale (GT5 F1 > DETAIL inspired): 0 = 100%, 1 = 50%, 2 = 25%, 3 = Off
    int fpsMode = 0;               // [GT6 0281] Render-only FPS mode: 0 = 60 FPS, 1 = 30 FPS, 2 = 90 FPS, 3 = 120 FPS, 4 = 144 FPS, 5 = Uncapped (live)
    int upscaleMode = 0;           // [GT6 0281] External upscaler plugin (DLSS/DLAA): 0 = Off, 1 = DLAA, 2 = Quality, 3 = Balanced, 4 = Perf, 5 = UltraPerf
    bool upscaleFg = false;        // [GT6 0281] External upscaler Frame Generation (requires DLL with RSX_UPSCALE_CAP_FG)
    bool shdsPrecompile = true;    // [GT6 0282] Background scan & warmup of local EMAIN.ELF SHDS shaders (MIT Project Tourline 5 inspired)
    bool autoDetail = true;        // [GT6 0242] Dynamic Auto-Detail & GPU Scale 60 FPS guard (MIT Project Tourline 5 port)
    bool camLoose = false;         // [GT6 0113] Looser Chase Camera (public issue #7; the RPCS3 patch by Edo for 1.22): the chase
    double camSpring = 90.0;       // camera's spring damper (the game's 300) and its largest angle (the game's 30) - gt6_trainer.cpp
    double camAngle = 35.0;        // chase_cam, live
    // [GT6 0215] RPCS3 community patches by AlexHaust (BCES01893 1.22), public, all off = the game as it is, live
    bool fovOn = false;            // Field of view: the race camera's vertical FOV (all four views) x fovPct / 100 (the constant degrees -> radians at 0x0112E518)
    double fovPct = 125.0;
    bool hideWheel = false;        // Disable Steering Wheel Rendering (g_gt6p_hide_wheel)
    int chaseRot = 0;              // [GT6 0223] Camera Rotation in Chase View: 0 = off, 1 = 360, 2 = 360 reversed, 3 = 270, 4 = 180 (g_gt6p_chase_rotation / _rot_milli)
    int roofRot = 0;               // Camera Rotation in Roof/Hood View: the same values (g_gt6p_roof_rotation / _rot_milli)
    int aspectMode = 0;            // Aspect Ratio: 0 = 16:9 (off), 1 = 21:9, 2 = 32:9 (g_gt6p_aspect; the HUD stays 16:9)
    bool glareOn = false;          // Lamp Glare Intensity: the lamp glare shader's intensity constant (guest data), 1.0 = the game's own
    double glareLevel = 0.5;
    bool scaleFixes = true;        // the resolution scale fixes (exposure, glare, smoke), automatic with the real resolution; off = never
    bool lanMode = false;          // [GT6 0114] LAN play without PSN (from the next start; main.cpp gt6_menu_setting_lan_mode)
    std::string offlineDriverName; // Local display only. Empty keeps the game's choice.
    double screenBright = 1.0;     // Brightness (2026-11-24, a player's report: "image is very dim"): the picture goes to the window as
                                   // out = in^(1 / this) - 1 = as the game draws it, live [GT6 0101]
    int menuLang = 0;              // [GT6 0087] 0 = by Windows' display language, 1 = Korean, 2 = English (from the next start)
    std::string gameLang;          // [GT6 0141] the game's own language: "" = by Windows' display language, else a code of the runtime's (en, en-gb, fr ...; main.cpp gt6_menu_setting_game_language)
    int lastPage = 0;
    // [GT6 0284] Optional pad input response curves (L2, R2, left stick X; PR #90 by not-brz), applied live in cellPad.c
    bool padCurves = false;        // false = stock GT6 (1:1 bypass), true = custom curves below
    double brakeDeadzone = 1.1;    // % (0..25)
    double brakeGamma = 1.70;      // exponent (0.4..3.5)
    double brakeMax = 100.0;       // % (75..100)
    double brakeCeiling = 90.0;    // % (40..100) max brake output sent to GT6
    double throttleDeadzone = 2.0; // % (0..25)
    double throttleGamma = 1.60;   // exponent (0.4..3.5)
    double throttleMax = 100.0;    // % (75..100)
    double steerDeadzone = 4.0;    // % (0..25)
    double steerGamma = 1.55;      // exponent (0.5..3.0)
    double steerDampMs = 24.0;     // ms (0..120, smooths abrupt snap turn-in)
    // [GT6 0285] Optional live suspension & tyre scaling (PR #91 by not-brz), off by default and forced off in LAN mode
    bool physEnabled = false;      // false = stock GT6 (original rates), true = scaled below
    double physSpring = 81.0;      // % (35..150) lower = softer springs & more body roll/pitch
    double physArb = 65.0;         // % (20..150) lower = softer anti-roll bars & more roll oscillation
    double physDamper = 72.0;      // % (30..150) lower = looser damping / longer chassis oscillation
    double physGrip = 90.0;        // % (60..125) scales peak tire friction (mu)
    double physSidewall = 75.0;    // % (45..135) lower = softer tire sidewall & rounder slip breakaway
};

unsigned toastSeq();               // counts the engine's / menu's messages (cheap: for the closed menu's notice)


struct RecentCar {
    int garageId = 0, carCode = 0;
    float pp = 0, ppTire = 0;
    std::string name;
    uint64_t seen = 0;             // GetTickCount64
};



struct Status {
    bool supported = false;        // the native bridge is ready for this game image
    bool external = false;         // the external trainer's heartbeat is in control: this engine stands back
    bool running = false;          // this engine holds the heartbeat
    int inRace = -1;               // -1 not known, 0 menus / garage, 1 a race is loaded
    bool cashFound = false;
    long long cash = 0;
    std::string bodyDeform;        // [GT6 0278] My-car visual body deformation protection status (Private & Public)
    int rulesOverflow = 0, rulesCount = 0;
    std::vector<RecentCar> recent;
    // scans (diagnostic)
    double lastScanMs = 0;
    unsigned scans = 0;
    // messages of the engine for the status line (newest last)
    unsigned toastSeq = 0;
    std::string toast;
    bool toastWarn = false;
};


struct Command {
    enum Kind {
        SetCashOnce,
        FillNames,
    } kind;
    long long a = 0, b = 0;
    std::string s;
    std::vector<int> values;
};

// ---- shared state (gt6_menu_engine.cpp) ---------------------------------------------------------------------
std::mutex& mx();                  // guards settings() and edit(); never held by the engine across a tick
Settings& settings();              // the menu edits it under mx() and calls markDirty()
void markDirty();                  // the settings changed: the engine saves them
void rulesDirty();                 // ... and writes the SQL rules again
Status status();                   // a copy
void post(Command c);
std::vector<std::pair<int, std::string>> carNames();   // every car name the game has shown since boot
std::string carName(int code);     // "" = the game has not shown it yet
void toast(const std::string& text, bool warn = false);

void engineStart();                // gt6_menu_install
void applyPadInput(const Settings& s);             // [GT6 0284] push input curve settings live to cellPad.c
void padSample(unsigned port, unsigned buttons);   // cellPad hook: what the game would get
void menuCaptures(bool on);        // the menu takes the pad: the hot keys (R1+X, L1) see nothing

}  // namespace gt6menu

#ifdef __cplusplus
extern "C" {
#endif
void gt6_menu_install(void);       // main.cpp, after gt6_trainer_init. GT6_TRAINER_MENU=0 = not installed.
#ifdef __cplusplus
}
#endif
