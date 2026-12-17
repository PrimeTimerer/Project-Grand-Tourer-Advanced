/* gt6_shds_scanner.h — [GT6 0282] Local EMAIN.ELF & runtime SHDS shader bundle scanner / precompile feeder.
 *
 * Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License) background
 * disc shader warmup. Zero game shader bytes or copyrighted assets are embedded in this codebase; at
 * runtime, the scanner reads ONLY the user's local EMAIN.ELF (and optional local user shader_cache
 * index of decrypted runtime SHDS bundles) to feed Patch 0176's b6 + DXC background precompiler.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gt6_shds_program_view {
    uint64_t       hash64;      /* FNV-1a 64-bit hash of microcode bytes */
    const uint32_t* words;      /* Big-endian RSX VP (4 words/inst) or FP (4 words/inst) words */
    uint32_t       word_count;  /* Multiple of 4 */
    uint32_t       attr_mask;   /* For VP: attribute input mask; for FP: 0 */
    uint32_t       out_mask;    /* For VP: output mask; for FP: 0 */
} gt6_shds_program_view;

typedef struct gt6_shds_stats {
    uint32_t bundles_parsed;
    uint32_t vp_total;
    uint32_t fp_total;
    uint32_t vp_unique;
    uint32_t fp_unique;
    uint32_t pairs_total;
    uint32_t scan_done;         /* 1 once async scan finished */
    uint32_t enabled;           /* 1 if enabled (GT6_SHDS_PRECOMPILE != 0) */
} gt6_shds_stats;

/* Parse all 'SHDS' bundles inside an in-memory buffer and append unique VPs/FPs to the catalog.
 * Returns number of valid SHDS bundles parsed from the buffer. */
uint32_t gt6_shds_scan_memory(const uint8_t* data, size_t size);

/* Parse all 'SHDS' bundles from a local file path (e.g. game/EMAIN.ELF). Returns valid bundle count. */
uint32_t gt6_shds_scan_file_w(const wchar_t* path);
uint32_t gt6_shds_scan_file_utf8(const char* path);

/* Start a non-blocking background scan of the user's local EMAIN.ELF (discovered relative to game dir /
 * GT6_EMAIN_ELF / cwd) plus any previously observed local user cache. Rollback: GT6_SHDS_PRECOMPILE=0. */
void gt6_shds_start_async_scan(const char* game_dir_utf8);

/* Live toggle from F2 menu (effective for next scan / Patch 0176 background warmup). */
void gt6_shds_set_enabled(int enabled);
int  gt6_shds_get_enabled(void);

/* Query current catalog statistics (thread-safe snapshot). */
void gt6_shds_get_stats(gt6_shds_stats* out_stats);

/* Indexed read-only access for Patch 0176 background precompile workers (safe after scan_done == 1,
 * or under internal lock copying view metadata). Returns 1 on valid index, 0 otherwise. */
int  gt6_shds_get_vp(uint32_t index, gt6_shds_program_view* out_view);
int  gt6_shds_get_fp(uint32_t index, gt6_shds_program_view* out_view);

/* Clear in-memory catalog (for unit tests / clean shutdown). */
void gt6_shds_reset(void);

#ifdef __cplusplus
}
#endif
