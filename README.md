# Project Grand Tourer Advanced

A native Windows PC port of **Gran Turismo 6** (PlayStation 3, Polyphony Digital / Sony Interactive Entertainment, European disc **BCES01893**, update **1.22**).

- The game's PPU code is statically recompiled to C++ with [ps3recomp](https://github.com/sp00nznet/ps3recomp). No emulator runs the game.
- RSX graphics are drawn with Direct3D 12.
- The launcher prepares everything from your own disc with one button and keeps itself up to date.

> **The game is not included.** You need your own copy of the European disc (BCES01893), as a decrypted ISO or as a folder copied from the disc.
> All rights to Gran Turismo 6 and to the data and code in it belong to Sony Interactive Entertainment and Polyphony Digital. This is a non-profit fan project. It is not affiliated with or endorsed by them, and this repository contains no game data.

[한국어 안내는 아래에 있습니다.](#한국어)

## Supported

- **Windows 10 / 11, 64-bit PCs only.** Steam Deck, Android, macOS, iOS and Linux are not supported, and support for them is not planned.
- **A CPU with AVX2:** Intel Core 4th generation (2013, Haswell) or newer, or AMD Ryzen or newer. On an older CPU (and many Pentium, Celeron and Atom models) the game stops with error 0xC000001D; the launcher checks this before the setup starts.
- **Recommended for smooth 60 FPS:** An **8-core / 16-thread CPU or high-wattage APU** (e.g. Ryzen 7 8840U / Ryzen 9 5900HX or equivalent desktop CPU and above). Ultra-low-power 15W 6-core laptops (such as Ryzen 5 7430U) hit hardware power/clock limits under GT6's 8–9 concurrent threads and 6,000–15,000 draw calls — use **Max FPS (angular cars)** + **720p** + **`F2 → Frame rate: 30`** on those machines (60 FPS is not targeted below 8-core / 28W+ class).
- **One region only: the European disc BCES01893** with its official update 1.22 (the launcher downloads it). Other regions are not supported, and support for them is not planned.
- **Frame rate & visual quality:** Choose directly on the launcher's **Home (Game Start)** screen between maximum 60 FPS gameplay and full SmoothMesh car curves (see [Frame Rate vs. Car Curves (SmoothMesh)](#frame-rate-vs-car-curves-smoothmesh) below).

## Frame Rate vs. Car Curves (SmoothMesh)

Gran Turismo 6 uses SPU-driven adaptive tessellation (**SmoothMesh**) for car bodies and wheel arches. Because full SmoothMesh subdivision across 16 cars adds heavy SPU + RSX draw load, you can choose your preferred balance directly on the **Launcher Home screen (right below Play)**, in **Launcher → Settings → Display**, or live in-game via **`F2 → Settings → Display`**:

| Mode | Visuals | Performance | Recommended for |
|---|---|---|---|
| **Max FPS (angular cars)** | Pre-#73 coarse car tessellation (wheel arches / curves may look slightly angular) | **Highest & most consistent 60 FPS** — drastically reduces SPU/draw load even in 16-car packs | Players who want locked, smooth 60 FPS racing above all else, and mid/low-end CPUs |
| **Auto (FPS first)** | GT6's original dynamic SmoothMesh LOD (scales down automatically under load) | High frame rate with natural LOD scaling | Balanced racing without hard clamping |
| **Showroom Full (default)** | **Full smooth car curves in Showroom / Garage / Menus**, dynamic SmoothMesh LOD during live races | Smooth racing while keeping crisp showroom/garage visuals | **Most players (default)** — best of both worlds |
| **Always Full (heavy)** | Maximum SmoothMesh subdivision forced everywhere, including 16-car races | Heavy SPU/RSX load in dense packs (expect drops below 60 FPS in heavy traffic) | High-end CPUs prioritizing maximum curve fidelity during gameplay |

> **Tip:** If you experience frame drops in dense 16-car packs or on lower-end CPUs, switch to **Max FPS (angular cars)** right below the **Play** button on the launcher Home screen (or switch live anytime in **`F2 → Settings → Display`**).

## Features

- **One-click setup** (launcher, **Install** page). The launcher:
  - finds your disc image or disc folder by itself (or you pick it), and unpacks the disc's files;
  - downloads the game's official updates 1.01 - 1.22 (about 12.5 GB) and the PS3 system software from Sony's servers, and the official RPCS3 build from its GitHub releases;
  - installs and checks everything (SHA-256 against the files the port was built from) and finishes the update merge the game itself does on its first start.

  RPCS3 is used only as a tool during the setup and is deleted afterwards. Everything happens out of sight; only a progress bar is shown. If the setup stops, starting it again continues where it stopped.
- **In-game menu (F2):** credit lock, career and licence unlock, PP lock, **My Car Visual No-Dent** (`F2 → Game · Unlock`), **PC mouse pointer in menus** (`F2 → Settings`), live SmoothMesh / shadow / FPS unlock / SHDS / external upscaler settings, in English or Korean.
- **LAN mode** (F2 menu, Network): race other PCs on the same network with the game's own hidden LAN mode, no PSN needed. **Looser chase camera** (F2 menu, Display), with its two values.
- **Launcher:** settings (Full HD and more), mods, save backups, logs, and automatic updates of the port.
- **Mods:** the GT6 Career Mod with the Spec II mod is imported in one step. Mods never change the game data: the game reads them first, so switching them off gives the original game at once.
- **Languages:** English and Korean (by Windows' language, or chosen in the launcher).

## Download and install

1. Download the zip of the latest release from the [Releases](https://github.com/PrimeTimerer/Project-Grand-Tourer-Advanced/releases) page and unzip it into an empty folder. The setup needs about 45 GB of free space while it runs; the finished installation uses about 29 GB.
2. Run `GT6 Launcher.exe`. Without game files it opens on **Install**. It looks for your disc by itself; if it does not find it, pick the ISO file or the disc folder. Press **Start setup**.
   - Downloading depends on your connection (about 20 minutes at 100 Mbps). Installing takes about 15 minutes.
   - No other window opens. You can do something else meanwhile.
3. Press **Play**.

**The first start:**
- Screen Adjust starts at 90 %. Hold Up to set it, then confirm.
- When the game asks for your name, a Windows input box opens. Type the name and press Enter.
- The first drive is a track day at Brands Hatch. Drive it to the end; then the main screen (My Home) comes up and the save is made.

The launcher holds no Sony keys. RPCS3 decrypts the game's executable and one system module during the setup; nothing of it is kept, and every result is checked against the hash of the file the port was built from.

## Mods

**GT6 Career Mod (+ Spec II mod)** by Lunard, based on Spec II Beta 7 (Nenkai, TheAdmiester), with features from Strato mod (Emivebe) and Performance mod (Plunke):

1. Start the game once, play to the main screen (My Home) so that the save is made, and close the game.
2. Download "GT6 Career mod ver. ….zip" from its [GTPlanet page](https://www.gtplanet.net/forum/downloads/gran-turismo-6-career-mod.7049/).
3. In the launcher: **Mods → Import archive…**, pick the zip. Spec II and the Career mod are switched on in the right order.

Start a new save when you first use the Career mod. This project never downloads, bundles or re-hosts other people's mods.

## Updates

The launcher checks this repository's releases once a day. A newer release is downloaded in the background and applied the next time the launcher opens. Game files, saves, settings and mods stay as they are.

## Recent Updates (2026-12-23 – 2026-12-30, Patches 0212–0242)

- **Patches `0234`–`0242` — Native 60 FPS Frame Stabilization (Tourline-5 Architecture), `#30` Cubemap Sanitization, `#101` DD Anti-Oscillation, `#102` Pause-Jitter Fix, `#107` DualSense Edge Rumble Balance & `#117` `L3+R3` Hints:**
  - **Native 60 FPS Frame Stabilization (`0234`–`0242`, inspired by Project Tourline 5 MIT):** replaces costly post-process overhead with pure-native RSX/CPU/SPU optimization — write-watch range tracking (`LD_WTRACK_0234`), draw-delta & opaque sorting (`0235`), shadow cascade caching & AVX2 SmoothMesh fast-path (`0236`), RSX sampler/descriptor pool fixes eliminating light/shadow flicker (`0237`), multi-threaded vertex staging + pipelined present overlap + adaptive command-ring headroom (`0238`), 4-buffer swapchain (`LD_SWAP_BUFFERS=4`), `RSX_DISPLAY_LOCK` (`LD_DISPLAY_LOCK_0242=1`, eliminates 59.94 vs 60.00 Hz micro-stutter), `RSX_SCENE_PACE` (`LD_SCENE_PACE_0242=1`), `RSX_SRV_FAST_DESC` / `RSX_TEX_SNAP_FAST` / `RSX_SHADER_WORKER_PRIO_RACE=lowest`, and **Dynamic Auto-Detail (`GT6_AUTO_DETAIL_0242=1`, F2 → Display toggle)** which proactively steps SmoothMesh LOD, half-rate mirror, and shadow resolution before frame drops and restores full quality when headroom returns.
  - **Dark/Glitched Car Reflections Fix (`#30`, `LD_CUBE_BORDER_0241=1`):** sanitizes `NaN` / `-Inf` / `+Inf` FP16 texels in bordered swizzled `fmt=0x9A` `8x8` reflection cubemaps (`unit=11`), preserving all finite non-negative texels bit-for-bit (live-confirmed catching `+Inf` texels on `0:067D9200` and `0:06E85980`).
  - **Direct-Drive Wheel Idle Oscillation Fix (`#101`, `GT6_NATIVE_WHEEL_ANTI_OSC_0241=1`):** smooths guest force before zero-lag viscous damping, widens idle `default_spring` resting deadband, and caps idle spring damping gain inside the delay-stable range (offline 4 ms DD simulation: `5.6x–9.9x` lower oscillation).
  - **Pause-Menu Jitter Freeze (`#102`, `LD_PAUSE_JITTER_FIX_0239=1`):** freezes Halton camera jitter when the in-race Pause menu holds the camera static (`draws <= 160` + unchanged VP matrix).
  - **DualSense Edge Rumble Balance (`#107`, `PAD_PS5_EDGE_RUMBLE_0241=1`):** raises curb small-motor default (`0x3000 -> 0x6000`), widens large-motor deadzone (`12 -> 32`) with a quadratic `x^2 * 65%` curve (`PAD_PS5_EDGE_LARGE_SCALE_0241`), and removes the forced residual floor so throttle/braking no longer drowns out curbs.
  - **Controller Menu Shortcut Hints (`#117`):** adds `L3+R3` toggle hints to the in-game F2 overlay banner, close button, and footer.
- **Patch `0233` — DLAA Pre-HUD Sharpness, Pipelined Race/Replay Start `preHUD230` Fix & Photo Mode Pre-Readback GPU AA (`#102`):**
  - **DLAA Pre-HUD Compositing (`LD_UPSCALE_PRE_HUD_DLAA_0233=1`, default ON, rollback `=0`):** extends `preHUD230` to `RSX_UPSCALE_DLAA` (`mode=1`, including `1440p` DLAA inside a `4K` window) by evaluating DLAA at `1:1` render size (`a->full`) and compositing sharp untouched 2D HUD/OSD pixels over the bilinearly presented DLAA 3D scene (`PIXEL_DIFFS=0` on WARP Debug; zero HUD blur in DLAA).
  - **Pipelined Race/Replay Start & Rewind Fix (`LD_UPSCALE_PRE_HUD_PIPE_0233=1`, default ON, rollback `=0`):** allows GT6's back-to-back triple-buffered FIFO burst (`display=0` + `display=1` rendered before `flip(0)` increments `g_ld_frames`) to capture every pipelined 3D scene into its own `ld_hud230[id]` slot while still blocking post-tonemap HUD draws on captured display buffers, widens `ld_hud_ready230` to GT6's 3-buffer ring (`<= 2` flips), delivers `on_present` per presented `preHUD230` buffer, and tracks `present_no_up233` so pipelined frames do not trigger false DLSS history cuts (`0` skipped displays, `0` unexpected cuts on WARP Debug).
  - **Photo Mode Pre-Readback GPU AA (`LD_UPSCALE_PHOTO_AA_0233=1`, default ON, rollback `=0`):** runs completed-surface edge-directed GPU AA (`ld_present_aa`, once per write generation when `LD_GPU_AA=1`) on upscaled display buffers before `photo230` `64x64` tile readbacks (`photo.dat`). Note: edge-directed FXAA improves jagged edges but does not erase GT6's `4x2` guest-pixel Bayer dither on car paint at `1.0x` vertical scale (`1920x1080`) — full 4K allocation (`LD_UPSCALE_PHOTO_0229=1`, `2.0x` vertical supersampling) remains recommended for dither-free photos.
- **Patch `0232` — DualSense Edge Improved Rumble Emulation (`#107`) & Submenu Mouse Navigation Stability (`#94`):**
  - **DualSense Edge Improved Rumble Emulation (`#107`):** sends the exact 47-byte `DS5EffectsState_t` report (`ucEnableBits3 |= 0x04` improved rumble emulation, `ucEnableBits1 = 0x02` without the legacy `0x01` binary bit) via `SDL_GameControllerSendEffect()` for DualSense Edge (`054C:0DF2`) on bundled SDL2 `2.32.10` (fixing SDL2's `< 0x0224` firmware-version misclassification of DualSense Edge USB FW `0200`/`0217`, upstream `SDL#13771`) and restores proportional high-frequency small-motor output (`0x3000` default) alongside the smooth large-motor curve, with clean stop-on-close, automatic fallback if `SendEffect` is unsupported, and independent rollback `PAD_PS5_EDGE_EFFECT_0232=0` (standard DualSense `054C:0CE6` untouched; offline unit-tested, live Edge hardware confirmation pending).
  - **Submenu Mouse Focus Stability (`#94`):** compares raw guest focus rectangles (`tap_from_raw`) instead of motion-expanded bounds so changing cursor direction mid-tap never triggers false focus changes or oscillation, smooths pointer motion into a short-window EMA vector so 2 px hand tremors cannot flip vertical sweeps sideways, prevents blocked vertical column edges from silently falling back onto the horizontal axis unless actively moving sideways, preserves compact-tab bounds on left-click within 48 px, and holds cross-axis jumps during active sweeps across differently shaped or vertically offset tiles such as Garage → Car Settings, Car List, and Career → License (`GT6_MOUSE_SUBMENU_0232=1` default ON, rollback `=0`; offline matrix and state-machine verified, live confirmation pending).
- **Patch `0231` — Upscaler `display=2` Pre-HUD Fix, 3D Garage Quiet Mode, Full PhotoCapture Lifecycle Bypass (`#102`), Setup Step 4 Headless Fallback (`#104`), Surface/Depth VRAM Reclamation (`#115`) & `#30`/`#96` Isolation Diagnostics:**
  - **Pre-HUD Triple-Buffer `display=2` Fix (`#102`):** accepts GT6's padded `1536x1408` clip on `display=2` (`0:0xCC0000`) when matching the `1440x1080` tone-map pass, fixing every-3rd-frame `preHUD230` skips that caused 20 Hz HUD/ReShade flicker and 3rd-frame DLSS history resets (`LD_UPSCALE_PRE_HUD_0230=1` default ON, rollback `=0`; verified 6/6 triple-buffer frames on D3D12 WARP Debug with 0 skips and 0 unexpected cuts).
  - **3D Garage / Showroom Quiet Mode (`#102`):** automatically holds zero jitter and zero motion vectors in 3D Garage/Showroom where race cameras do not run, emitting a single transition cut without wiping history every frame (`LD_UPSCALE_GARAGE_0231=1` default ON, rollback `=0`; racing camera reprojection remains active).
  - **Full PhotoCapture Lifecycle Bypass (`#102`):** hooks `GTRender::PhotoCapture` enter, tile/stitch (`this+0x78`), completion, and abort destructors (`photo230_044.cpp`, 6 hooks) so upscaler bypass stays continuous across RSX flushes and stitch passes until photo capture finishes (`LD_UPSCALE_PHOTO_AUTO_0230=1`, rollback `=0`; pre-launch `LD_UPSCALE_PHOTO_0229=1` remains available for native-resolution RT photo sessions).
  - **Setup Step 4 `--headless` Fallback (`#104`):** adds automatic `--headless` retry to `SetupAgent.Key()` and `SetupAgent.Decrypt()` when RPCS3 `--no-gui` exits early, times out, or crashes with Qt `0xC0000409`, matching the fallback already used by Firmware and Package steps.
  - **Surface & Depth-Buffer VRAM Reclamation (`#115`):** automatically reclaims long-idle and `guard_dead` offscreen color surfaces and depth buffers (preserving slot 0, display buffers, and active/upscaler-pinned targets) during 5-second VRAM ticks and when the 512-slot tables fill, frees `fb_tex`/`swin[]`/`guard_*` buffers on shutdown, and reports `surf=.../512 z=.../512 srec=... zrec=...` in `[vram]` logs (`LD_SURF_RECLAIM_0231=1` default ON, rollback `=0`; verified 600 surfaces + 600 zdepths with 0 COM leaks on WARP Debug).
  - **`#30` & `#96` Zero-Overhead Diagnostics:** adds opt-in `#30` cubemap isolation switches (`LD_CUBE11_WHITE_0231=1`, `LD_CUBE14_BLACK_0231=1`, default OFF) and `#96` F11 `clip231`/`col0_231` fields on `0:0FFFFDC0` draws to isolate remaining track-only dark patches and Results-screen background behavior.
- **Patch `0230` — Display Surface Ownership (`#96`), Pre-HUD Super-Resolution Evaluation, Automatic Photo Tile Bypass & Default Upscaler Motion Vectors (`#102`):**
  - **Display Surface Ownership for Same-Address Views (`#96`):** selects the latest compatible display surface covering the same display memory before partial clears or UI blending (`LD_POSTRACE_BG_0230=1` default ON, rollback `=0`; `LD_DISPLAY_ALIAS_0229` remains independent) and extends F11 captures (`LD_FLAG_DUMP_HOTKEY=1`, `LD_FLAG_DUMP_LIMIT=2048`) with preceding composite, ownership, and clear-mask diagnostics. Live confirmation of both post-race screens (track title after flag and Results replay background) remains pending hardware verification.
  - **Pre-HUD Super-Resolution Evaluation (`#102`):** runs external super-resolution evaluation right after recognized 3D tone-mapping passes and composites changed 2D HUD/UI pixels afterwards without feeding HUD pixels into temporal history, including HUD draws one flip later (`LD_UPSCALE_PRE_HUD_0230=1` default ON, rollback `=0`; DLAA, Frame Generation, and unrecognized pass boundaries stay on the existing display path). Live DLSS HUD text quality across presets remains pending hardware confirmation.
  - **Automatic Photo Tile Bypass & Default Motion Vectors (`#102`):** signals the renderer from PhotoCapture tile blocks to pause jitter and upscaler evaluation for tagged tiles and reset history when racing resumes (`LD_UPSCALE_PHOTO_AUTO_0230=1` default ON, rollback `=0`). Because automatic bypass keeps the session's existing render targets, native 4K equivalence is not guaranteed when started at a reduced resolution — pre-launch `LD_UPSCALE_PHOTO_0229=1` remains available for dedicated full-session photo bypass. Motion vectors now default ON when an external upscaler is active (an explicit `RSX_MV=0` still disables them; no overhead when external upscaling is inactive).
- **Patch `0229` — Display Alias, Cube Reflection sRGB, Upscaler Camera Latch & Photo Bypass, General Submenu Mouse, DualSense Edge Curve, UI Stencil & Low-End Sync (`#104`, `#96`, `#30`, `#102`, `#94`, `#107`, `#112`, `#113`):**
  - **Setup Executable Check Diagnostics (`#104`):** separated Windows helper exit-code retrieval failures from post-exit `EMAIN.ELF` verification failures in `launcher/SetupRun.cs` (distinct `executable:` status reporting; keeps mandatory output validation intact).
  - **Post-Race Display Alias & F11 Transfer Diagnostics (`#96`):** preserves the latest background when UI blending switches between padded and visible views of the same display address (`LD_DISPLAY_ALIAS_0229=1`, rollback `=0`) and records display transfers + draw-list truncation (`truncated`) in F11 captures (`LD_FLAG_DUMP_HOTKEY=1`, `LD_FLAG_DUMP_LIMIT=2048`). Cross-buffer transfers between separate flip buffers remain under live verification.
  - **Reflection Cubemap sRGB Filtering (`#30`):** decodes eligible gamma-enabled RGBA8 render-target cubemaps before GPU filtering (`LD_CUBE_SRGB_0229=1`, rollback `=0`). Car-body dark patches beyond 512 draws remain under live verification.
  - **External Upscaler Camera Latch & Photo Session Bypass (`#102`):** synchronizes competing per-frame camera submissions and latches the matching primary camera pose to its depth pass (`LD_UPSCALE_CAM_LATCH_0229=1`, rollback `=0`), and adds an opt-in full-session external upscaler bypass (`LD_UPSCALE_PHOTO_0229=1`, set before launch; clear or `0` and restart to resume upscaling) for clean tiled Photo Mode shots. Live London jitter and tiled photo quality remain pending hardware confirmation.
  - **General Submenu Mouse Navigation (`#94`):** extends directional focus handling beyond My Home to compact focus boxes in horizontal lists, vertical lists, and grids (`GT6_MOUSE_GENERAL_0229=1`, rollback `=0`; My Home keeps independent `GT6_MOUSE_MYHOME_0226` handling; `891/891` matrix checks PASS).
  - **DualSense Edge Rumble Tuning (`#107`):** adds an Edge-only (`0x0DF2`) large-motor dead zone (default `12`, `PAD_PS5_EDGE_LARGE_DEADZONE_0229`) and softer ~1.5-power low-level attenuation (`PAD_PS5_EDGE_RUMBLE_0229=1`, rollback `=0`) while keeping regular DualSense (`0x0CE6`) identical across all 256 levels and optional SDL2 small-channel testing (`PAD_PS5_EDGE_SMALL_LEVEL` / `PAD_PS5_EDGE_SMALL_SCALE_0229`).
  - **Translucent UI Stencil Partial Refresh (`#112`):** accumulates dirty regions for packed UI depth/stencil updates with fast `AAFF` remapping (`LD_UI_STENCIL_0229=1`, rollback `=0`; synthetic GPU dispatch groups `14,004 -> 510`, mapping cycles `-78.1%`).
  - **Low-End Mode Sync Policy (`#113`):** stops Low End mode from forcing an unsynchronized present interval when the 30 FPS cap is off (`GT6_LOWEND_SYNC_0229=1`, rollback `=0`; keeps 30 FPS cap, AA off, and 80 ms audio buffer). Main-menu background spheres and track-load audio dropouts remain under investigation.
- **Patches `0226`–`0228` — My Home Label Hitbox, Offline Player-1 Driver Name & UTF-8 Setup Console Isolation (`#94`, `#111`, `#103`, `#30`, `#96`, `#102`, `#107`):**
  - Fixed My Home first-column label hit testing and gutter click exclusion (`GT6_MOUSE_MYHOME_0226`), initialized F11 capture from `LD_FLAG_DUMP_HOTKEY=1` alone, and added `present`/`display`/`scanout_ea` frame headers.
  - Added an **Offline driver name** field (`F2 → Settings → Network`, up to 31 UTF-8 bytes) with multi-byte / IME commit support and pending-save retry (`#111`), plus agent-owned temporary console CP `65001 -> 437` switching and `conAlloc`/`conCPBefore`/`conCPAfter`/`conCPState` diagnostics (`#103`).
- **Patch `0225` — My Home Horizontal Mouse Navigation Fix (`#94`), Live 24 KB PS Preseed Expansion & Low-CPU PGO Build Pipeline:**
  - Fixed horizontal column-sweep jumps in My Home's first menu column (`choose_step_dir` intentional horizontal sweep preference + `hold_blocked_horizontal`, default ON, rollback `GT6_MOUSE_HORIZ_0225=0`, `407/407` regression matrix PASS).
  - Widened shader preseed buffer (`16 KB -> 24 KB`) and added 4 verified recurring 24 KB race pixel shaders to the O(1) async preseed table (`LD_SHADER_HINTS_0225=1` default ON, rollback `=0`) while keeping `preseed_enabled=1` active in default idle prepare mode.
  - Added full 4 GiB software write-watch shadow attribution (`rsx_draw_engine.c` guest readbacks + `[ww-gap-0225]` diagnostics; `LD_WW_BITMAP_0222=0` default OFF) and opt-in `0x14480` SmoothMesh car-local shadow telemetry (`GT6_CAR_KEEP_0222=0` default OFF).
- **Patch `0224` — Redirected `PS3_QUIET=1` Logging Fix (`210x` Smaller Logs), Preseed Activation & 4 GiB VRAM Write-Watch Shadow Audit:**
  - Fixed redirected `stderr` (`tty=0`) ignoring `PS3_QUIET=1`, eliminating >1M lines of per-frame `[evt]`/`[WAIT]`/`[SPU]` lock contention (`test_stdio_verbose_0224` `7/7` PASS).
  - Fixed `LD_SHADER_PRIORITY_PRESEED_0222` retry lockout and default activation when idle prepare is active; expanded software write-watch shadow coverage to the full 4 GiB guest space (covering RSX VRAM `0xC0000000+` and `sys_memory.c`).
- **Patch `0223` — Flag Logo Interior Fix, Nonadjacent SRV Cache, RT Dump Telemetry & Live Inlined AVX2 Cull (`#108`, `#96`):**
  - **Waving Flag Logo Interior Fix (`#108`):** fixed `_rsx_divsq` in `rsx_fp_decompiler.c` so `OP_DIVSQ` without `FP_OUT_SAT` returns signed `±1e18` (clamped to `±65504`) instead of `0.0` when `ddx/ddy == 0` in solid interiors (`n != 0`), restoring vivid logo interiors while keeping AA edges and `n == 0` unchanged (verified by `test_flag_logo_108.c` on D3D12 WARP Debug and `103/103` `test_fp_decompiler.c`).
  - **Render-Target Dump Telemetry (`#96`):** added per-draw `rt_ea=%08X tgt=%u` to F11 `flag_frame_*.txt` dumps in `rsx_live_draw.c` to pinpoint display-buffer / surface aliasing across Results compositing passes.
  - **Nonadjacent 256-Entry SRV Cache & Live `[rsx-0222]` Telemetry:** wired `rsx_material_0222.h`'s 256-entry nonadjacent SRV cache (`LD_RSX_SRV_CACHE_0222=1`, default ON, rollback `=0`) into `srv_table()` with independent `srv_generation` invalidation (preserving the 2048-entry material/PSO index on ring resets), hooked `rsx_ww_note_write()` into `LD_WW_BITMAP_0222` mode `1/2`, fixed mode `2` `bm_missed` shadow auditing, and added 5-second `[rsx-0222]` telemetry.
  - **Live Inlined AVX2 Cull (`GT6_NATIVE_SPU_0222`):** inlined the 8-triangle AVX2 determinant kernel directly inside `gt6_native_cull_13d20` (`1.223x` full-loop speedup, `R3_DIFFS=0 BYTE_DIFFS=0`) and added `[gt6-ck]` shadow telemetry.

- **Patch `0222` — Phase 0 + Phase 1 + Phase 2 Foundation (Zero-Regression Gate, SYSRV, DXC Pre-Seed, Material Index, Write-Watch Bitmap, 2W Front-End, CarKeep & AVX2 Cull):**
  - Added the automated 4-tier release gate (`tools/verify_release_gate.py`) and `check_nv40_resets.py` to prevent silent state/PGO/shader regressions.
  - Fixed `GT6_SYSRV_LIFT` `0x029EC` (`stop 0x101`) exit handling in `spu_channels.c` (kept opt-in), added cache-line-aligned `SPU_DMA_FAST_0222` gate (default ON, rollback `=0`), and added `_mm_pause()` inside sub-ms `usleep` spins (`SYS_USLEEP_PAUSE_0222`, default ON).
  - Upgraded `rsx_priority_0217.h` with a collision-free O(1) lookup table and `LD_SHADER_PRIORITY_PRESEED_0222` (default ON) to promote recurring hot PSOs on first encounter.
  - Added modular RSX front-end headers wired cleanly into `rsx_live_draw.c`: `LD_RSX_MATERIAL_0222` persistent 2048-entry pipeline/SRV index (default ON, `22.34x` vs linear scan), `LD_VCONST_DIRTY_0222` upload skip (default ON), `LD_WW_BITMAP_0222` 8 KB lock-free software dirty-page bitmap (default `0` OFF / `=2` shadow audit / `=1` active, with `LD_WW_KEPT_SKIP_0222=1` `RSX_KEPT_EA` exclusion), and `rsx_frontend_0222.h` 2-worker chunked draw-prep dispatcher (opt-in `0` default).
  - Added Phase 2 foundation `gt6_carkeep_0222.h` (`GT6_CAR_KEEP_0222`, default `0` OFF / `=2` shadow parity / `=1` active in `0x13D20`) and bit-exact 8-triangle AVX2 determinant kernel (`1.31x`, `BIT_DIFFS=0`), plus standalone `0220` test stubs in `test_priority_0217.c` and `test_rsx_0219_resize_overlay_sync.c`.

- **Patch `0221` — Headless PKG Retry, Setup Decrypt Hardening, Live Racing DLSS Camera Priority, DualSense Edge Rumble, Mouse Vertical Nav & MRT Mask Reset (`#104`, `#103`, `#102`, `#107`, `#94`, `#96`):**
  - **Headless Package Install Fallback (`#104`):** retries `--headless --installpkg` with stale-log-safe `PackageEvidence` validation and `RPCS3.log` tail reporting when the GUI PKG dialog fails to open or exits early (e.g. under Wine after the Qt crash).
  - **Setup Decrypt Hardening (`#103`):** closes `process.StandardInput.BaseStream` directly via `WritePipeInputAndClose` (eliminating a trailing 3-byte UTF-8 BOM emitted by `StreamWriter.Dispose()`), resets `CONIN$` mode strictly to `ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT` with `FlushConsoleInputBuffer` and `MapVirtualKeyW` scan codes, and adds non-secret diagnostics (`valid`, `keyLen`, `conCP`, `conMode`, `conLeft`).
  - **Live Racing Camera Priority for DLSS MVs (`#102`):** upgrades `glare_site` (`0x008C9900`) main-scene camera capture (`prio=1`) over secondary `PassAddLight::render` (`0x008D1278`, `prio=0`) writes for the same frame sequence (`LD_UPSCALE_CAM_PRIO_0221=1`, default ON; `cam_upgrades=` in `diag218`).
  - **DualSense Edge Rumble Fix (`#107`):** disables the small VCM motor (`hi=0`) on DualSense Edge (`0x054C:0x0DF2`) under SDL `< 3.4.0` (bundled SDL2 `2.32.10`, avoiding `SDL#13771` constant throttle rumble) while keeping large-motor impacts active and standard DualSense (`0x0CE6`) unchanged (`PAD_PS5_EDGE_SMALL_LEVEL` override).
  - **My Home Vertical Mouse Nav (`#94`) & `TARGET_1` MRT Mask Reset (`#96`):** added movement-direction-aware `choose_step_dir()` so vertical mouse moves near column gaps stay vertical across 1080p–4K, and seeded `rsx->regs[M_MRT_COLOR_MASK >> 2] = 0x0000FFF0u` at `rsx_dispatch_init()`.

- **Patch `0220` — True Depth + Camera-Reprojection Sub-Pixel Motion Vectors for External Upscalers / DLSS (`#102`):**
  - Captures GT6's live 3D `View` (`0x1706`) and `Proj` (`0x1701`) matrices from guest memory (`gt6_upscale_cam_0220.h`) and feeds true camera-reprojection sub-pixel motion vectors to external upscalers (`LD_UPSCALE_MV_MODE_0220=reproj|zero|block`, default `reproj` when valid camera matrices + depth are present), eliminating the distant-building "heat haze" wobble caused by 8×8 color block matching.

- **Patch `0219` — Window-Resize Crash, UTF-8 BOM Decrypt, Mouse Canvas, DualSense, Simagic & Shader Fixes (`#103`, `#106`, `#94`, `#107`, `#105`, `#30`, `#96`, `#71`):**
  - **Setup Decrypt on UTF-8 Windows (`#103`):** fixed `.NET 4.8` `StandardInput` prepending a 3-byte UTF-8 BOM (`CP=65001`) onto the 32-hex KLIC line (which caused RPCS3 to reject it with `Hexadecimal only, 32 characters:` / `code 4`) by writing raw BOM-free ASCII bytes directly to the stdin pipe stream and enforcing `ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT`.
  - **Window Resize Crash (`#106`):** recreated backbuffer RTVs synchronously after `ld_rec_sync()` in `ld_backbuffer_follow()` (plus null-backbuffer guard) and isolated ImGui 1.92 font-atlas uploads onto a dedicated Direct command queue (`g_texQueue`), eliminating the `0xC0000005` `nvwgf2umx.dll` crash on resize/maximize with `LD_REC_THREAD=1` and `LD_REC_OVERLAY_ASYNC=1`.
  - **PC Mouse Menu Navigation (`#94`):** replaced the hardcoded `1920x1080` coordinate space in `gt6_mouse.cpp` with GT6's live guest UI canvas (`0x0166D384`/`0x0166D380`, e.g., `1440x1080` anamorphic / `1280x720`) mapped through the active letterbox/pillarbox picture rect, fixed horizontal column-gap focus ping-pong, and aligned `pad_report_length` (`0x7A -> 20`, `0x7C -> 24`).
  - **DualSense / Edge Rumble & Paddles (`#107`), Simagic P1000 Aux Pedals (`#105`), & Pad Gamma (`#71`):** added PS5 VCM rumble scaling (`PAD_PS5_RUMBLE_0219=1`, default ON) to stop constant high-frequency buzzing on throttle, enabled DualSense Edge (`0x054C:0x0DF2`) rear paddles (`PADDLE1..4`) via `PAD_EXTRA_BUTTONS`, added Simagic standalone pedal aux detection and `GT6Wheel.txt` axis-0 steer/throttle collision guard, and lowered the minimum pad gamma clamp to `0.20` (slider `0.25`).
  - **HDR Masked Clear, Target-B Mask & F11 Capture Limit (`#96`, `#108`):** extended `ld_mask_pso198` masked clears to `R16G16B16A16_FLOAT` (`0x0B`) and `X8R8G8B8` (`0x05`), fixed single-target `B` `M_COLOR_MASK_MRT`, and expanded `LD_FLAG_DUMP_LIMIT` (default `512`).
- **Launcher Decrypt & Firmware Diagnostics (`#103`, `#104`, Patch `0218`):**
  - Renamed the EMAIN decrypt staging directory from `_setup/key` to `_setup/stage` so redaction never strips the decrypt failure path, switched console key injection to Unicode `KEY_EVENT_RECORD` pre-buffered before process start, and added sanitized `CONOUT$` tail logging on failure.
  - Added an automatic `--headless --installfw` fallback retry and `RPCS3.log` tail reporting when GUI firmware installation exits without opening a window, building on `0217`'s firmware detection improvements.
- **Fanatec FFB Pairing & External Upscaler Jitter Alignment (`#101`, `#102`, Patch `0218`):**
  - Fixed Fanatec multi-interface pairing (`PAD_FANATEC_FFB_0218=1`, default ON) so enabling `GT6_NATIVE_WHEEL_TORQUE=EXPERIMENTAL` preserves the `8/108/1` steering/pedal interface (including axis-4 brake) while routing haptic FFB to the companion `12/63/4` endpoint when the primary interface lacks haptic support.
  - Extended external upscaler / DLSS sub-pixel jitter (`LD_UPSCALE_JITTER_DREAD_0218=1`, default ON) to depth-tested `M_DEPTH_WRITE=0` 3D passes targeting the active scene buffer (with optional `LD_UPSCALE_JITTER_SIGN_0218=-1` sign override, `LD_UPSCALE_DIAG_0218=1` telemetry, and `0217`'s one-switch `LD_UPSCALE_STABLE_0217=1` spatial fallback).
- **Recurring Shader Prioritization, Idle DXC Prepare & Fresh `0218` PGO (Patches `0212`–`0218`):**
  - Added idle-gated DXC shader preparation (`0212`), recurring shader prioritization (`0217`), wheel/pedal bridge hardening (`0212`–`0215`), and a fresh `0218` Clang PGO profile measured across shader preparation and live 16-car replay driving.

## Earlier Updates (2026-12-18 – 2026-12-23, Patches 0178–0211)

- **RSX Vertex-Pull, Index, SmoothMesh & SPU Acceleration (Patches `0178`–`0210` + Fresh `0210` PGO):**
  - **16-Bit Compact Index & Pull Packing (`LD_INDEX16_0195`, `LD_PULL_PACK_0201..0204`, `LD_PULL_GAP_0205`, `LD_PULL_RING_0207`, `LD_PULL_WIDE_0207/0208`, `LD_INDEX_RESIDENT_0209`):** cuts live index-buffer ring bandwidth by **~52%** and CPU witness copies by **~85%** (`bypass_rate ~93%`, zero ring waits), while keeping all experimental `0210` multi-worker/producer switches opt-in OFF by default.
  - **SPU & PPU Fast Paths (`SPU_CODE_RANGE_0195`, `SPU_GET4_0199`, `SPU_PUT4_0205`, `GT6_REQ_SCAN_0203`, `PPU_CAS_NOTIFY_0204`, `PPU_RESV_RELEASE_0207`, `args195_img224/236/249`):** reduces SPU overlay code-page rebuilds by **~92%** and PPU reservation retries by **~96%**, and adds AVX2 SmoothMesh BE38/window/bounds/stream optimizations (`0185`–`0201`).
  - **Bug Fixes & Stability (`#93`, `#76`, `#30`, Patch `0198`):** fixes `#93` SPU DMA repeat stall (`SPU_DMA_CLOCK_0198`, `SPU_DMA_PROGRESS_0198`, `SPU_DMA_OWNER_0198`), adds automatic Windows SDK `dxcompiler.dll` discovery with safe FXC fallback (`#76`, `RSX_DXC_LOADER_0198`), fixes masked color clears (`LD_MASKED_CLEAR_0198`) & cold cube self-reads (`LD_CUBE_FIRST_FILL_0198`), and hardens menu mouse focus (`gt6_mouse_focus_0198.h`).
  - **Live Regression Fix (`Patch 0211`):** sets `GCM_HALT_POLL_0199`, `GCM_HALT_ACK_0202`, and `LD_DXC_PREPARE_0198` to opt-in (default OFF) after live verification showed they caused HALT wakeup stalls (`35.5 → 122.5 ms`) and cold-boot DXC shader-prepare storms — recovering full `0210` gains (`p95 20.23 ms`, `p99 31.51 ms`, `>20 ms` frames cut vs `0193`).

## Previous Updates (2026-12-16 – 2026-12-18, Patches 0164–0177)

- **ESC Quit Confirmation Fix (#86) & Optional Pad Input Response Curves (#71 / PR #90, Patch `0177`):**
  - Fixed the ESC quit confirmation dialog in GT6's live window backend (`rsx_null_backend.c`), matching `PS3_ESC_QUIT` (`confirm` default / `off` / `instant`) and restoring borderless fullscreen cleanly on Cancel.
  - Added an optional **Input** tab in the F2 menu (`F2 → Input`, contributed by **not-brz** in PR #90): deadzone, gamma, saturation, ceiling for L2/R2 triggers, and deadzone, gamma, and optional rate damping for left-stick steering with a live raw-vs-shaped telemetry & curve graph. **OFF by default (1:1 stock bypass; native wheel LDD path unaffected).**
  - Added an optional **Physics** tab in the F2 menu (`F2 → Physics`, contributed by **not-brz** in PR #91): live scaling for spring rates (static ride height preserved), anti-roll bars, dampers, peak tyre grip, and tyre sidewall stiffness from clean stock snapshots. **OFF by default (zero overhead when off) and forced OFF in LAN mode.**
  - Clarified external upscaler plugin detection (`#92`): `gt6_upscale_dlss.dll` must be an ABI v1 bridge DLL exporting `rsx_upscale_plugin_query_v1` (`include/rsx_upscale_plugin.h`), not a directly renamed `nvngx_dlss.dll`.
- **16-Car 60 FPS RSX / D3D12 / SPU Breakthrough (Patches `0164`–`0176`):**
  - **DXC Shader Model 6 (`RSX_DXC_FAST`, default ON)** with automatic FXC fallback — compiles RSX shaders cleanly to SM6 DXIL (`~1.78×` faster cold shader compiles) and pairs with **Local Disk Shader Warmup (`SHDS`, default ON)** to pre-scan embedded `EMAIN.ELF` shader bundles in the background at startup and cut first-drive shader stutter.
  - **Dynamic `b6` Fragment State (`LD_FP_DYN_B6`, default ON):** packs volatile RSX fragment state (alpha test, fog, gamma/sRGB, write-masks, viewport flags) into dynamic root constants, cutting HLSL shader permutations by up to **12×** and sharply reducing mid-race PSO churn.
  - **Active-Register Vertex Cache (`0176`), `O(sub)` Write-Watch & Spatial Texture/VP/PSO Caching (`0164`–`0172`):** tracks only active RSX vertex attributes, coalesces Write-Watch queries, caches VP/texture/sampler bindings spatially across frames, reduces draw-ring packet size, and eliminates GCM HALT wakeup stalls (`busy ~5.9 ms/f`, `59.5+ FPS` measured in 16-car Indianapolis/Spa tests at real 1080p with fresh multi-track PGO).
  - **SPU SIMD & Codegen Acceleration (`0176` + `tools/spu_tour5_codegen.py`):** SSE4.1 SPU integer helpers (`spu_codegen_helpers.h`) and in-TU indirect-branch dispatch + pure basic-block merging inspired by **Project Tourline 5** (MIT License).
- **My Car Visual No-Dent (`F2 → Game · Unlock → Body Visual Protection`):** Prevents visual body dents, paint scratches, and bumper detachment on **your own car only** (AI cars still dent normally; collision physics stays untouched), and repairs existing visual dents live when toggled ON.
- **PC Mouse Pointer in Menus (`F2 → Settings → PC mouse pointer in menus`):** Navigate GT6 menus directly with the Windows mouse cursor (left-click = Cross/select, right-click = Circle/cancel; any gamepad/keyboard press seamlessly restores focus).
- **Live F2 Display Controls & Open Upscaler ABI v1:** Live Shadow Quality (`Default 100%` / `Off`), Render-Only FPS Unlock (`60` / `30` / `90` / `120` / `144` / `Uncapped`), Disk Shader Warmup (`SHDS`), and an open pure-C external upscaler / NVIDIA DLSS / DLAA / Frame Generation plugin ABI (`include/rsx_upscale_plugin.h` + `plugins/dlss_plugin_abi_example/`).

## Earlier Updates (2026-12-14 – 2026-12-16, Patches 0154–0163)

- **Launcher Home SmoothMesh Picker & #73/#81 balance:** Added a 4-way **Car curves (SmoothMesh)** selector (`Max FPS` / `Auto` / `Showroom Full (default)` / `Always Full`) directly on the Launcher Home screen below Play, synced two-way with Launcher Settings and in-game `F2 → Settings → Display`.
- **RSX & SPU 60 FPS overhaul (Patches `0154`–`0163`):** Re-enabled sRGB framebuffer mirror caching, expanded UMA vertex-slab reuse and GPU vertex-pull fast paths (eliminating redundant write-combined uploads and dirty-buffer hashing), removed per-draw write-watch locking, raised startup PSO prewarm indexing (`98,304` recipes) with async read-only stencil deferral and hot-key persistence, accelerated GCM HALT wake-on-PUT and adaptive SPU wake spinning, and expanded bit-exact AVX2/FMA native SmoothMesh SPU acceleration to **9 hooks** (`0x11590`, `0x11698`, `0x11298`, `0x11548`, `0x11C38`, `0x0BE38`, `0x14480`, `0x0C250`, `0x11B30`).
- **Controllers, Wheels & Quality of Life (#84, #86, #87, #89):** Added an ESC quit confirmation guard (#86), fixed keyboard arrow double-skipping in GT6 menus and F2 overlay (#87), fixed DualShock 3 DsHidMini SXS pressure-sensitive button offset (`14 -> 15`), hotplug reconnect & handle leaks (#84), fixed Logitech G29 initial clutch/auxiliary pedal reads and G27/G29 H-shifter `0x91` handling (#89), and resolved runtime syscall/thread/mutex leaks (`0159`).

## Earlier Debugging & Fixes (2026-12-06 – 2026-12-07)

- **Save & stability hardening (#56, #51):** Fixed 3-party SPU lock-line sweeper TOCTOU races (`spu_coh_sweep`), lock-free `MFC_GETLLAR` torn 128-byte reads, and `SPU_RdEventStat` (`ch=0` / `pc=0x011A8`) lost wakeups; hardened `cellSaveData` with atomic temp-file writes + serialization locks; fixed `cellFs` POSIX open flags, FD locking, `O_RDWR` seek barriers, overlay write isolation, and `ppu_fs` write-offset prefault/locking.
- **Disk I/O, mechanical HDD & SSD wear (#55):** Added automatic rotational-HDD detection (`StorageDeviceSeekPenaltyProperty`, override via `LD_PSO_LOW_IO=0|1`) that serializes loose-file prewarm reads to 1 `IoPriorityVeryLow` worker with gentle pacing (`LD_PSO_LOOSE_PACE_MS`), skips background `[shader-memory]`/`[shader-prepare]` seek storms on HDD, eliminates the multi-second `FindFirstFileA` directory scan (`FindFirstFileExA` + direct pack-index boot), and streams `pipelines_v1.pack` on Run 1 with zero double reads and partial commit on early exit. Removed `MOVEFILE_WRITE_THROUGH` platter flushes from regenerable shader cache writes and stopped `[shader-prepare]`/`[shader-memory]` cleanly at exit. Zero behavior change on SSDs.
- **Shadows, car paint, night specular, SSR5 night lighting, sun & HUD visuals (#30, #46, #9, #33, #34, #50, #42, #41, #54, #44, #10):** Fixed `rsx_live_draw_is_gpu_depth` / `ld_depth_resolve_pso` hijacking `SubReflect` dynamic env-map mipmaps (D16 2 B/px shadow false 4 MB span) and 1440p/4K `0:0x22C0000`/`0:0x2560000` color/auto-exposure blits, fixed format-aware `surface_containing_bpp` on the dual-format `0:0x2560000` exposure/glare atlas, fixed `ld_color_surface_get` Pass 1 bpp matching, restored `4<->2`/`4<->1` cross-bpp surface aliases while preserving `4<->8` separation, routed `surface_cube_window` through `ld_bind_surface_srv`, and fixed `B8` alpha / `remap==0` guards. Includes all `0126`/`0128` FP/VP NaN-safe math, `SRV_BLACK_CUBE`, HUD `B8` band, and 64 KB spatial 2D coherency fixes.
- **Headlights — L3 toggle, ~17:00 dusk auto-lights & unlit tunnels (#34):** Added L3 (`L` / `3` on keyboard; `4` for R3) `Auto -> Low -> High -> Off` cycling with passing flash (`GT6_HEADLIGHT_L3=0`), staggered 16:55–17:00 CPU dusk auto-headlights, and tunnel/twilight Low Beam + 3D road-beam promotion (`GT6_AUTO_DUSK_LIGHTS=0`).
- **2P Split-Screen, 21:9/32:9 Ultrawide & 60 FPS consistency (#21, #2, #18):** Fixed split-screen `1440x540` sub-rect sharing on `1440x1080` surfaces, snapped F2 `21:9` / `32:9` output and 3D camera aspect to real ultrawide monitors (`LD_PRESENT_ASPECT`, 0 px side bars), and unified Adhoc/menu `FrameInterval` (`0x005F0E3C`) pacing.
- **Gamepad steering, universal native FFB wheel bridge & audio (#57, #32, #49, #27, #39, #46, #52):** Added DS3 squircle stick mapping (`PAD_STICK_SQUIRCLE`), fixed SDL2/XInput centering, deadzone stacking, Y-invert wrap, and PS3 wire header (`0x7C`); expanded the runtime opt-in native USB wheel & FFB HLE bridge (`GT6_NATIVE_WHEEL=1` / `GT6_NATIVE_G27=1`, motor OFF unless `GT6_NATIVE_WHEEL_TORQUE=EXPERIMENTAL` / `GT6_NATIVE_G27_TORQUE=EXPERIMENTAL`) beyond G29/G923 to Logitech RS50/G PRO (`046d:c272`/`c268`/`c276`), G920, G27, DFGT, G25, and non-Logitech DirectInput FFB wheels (Thrustmaster, Fanatec, Moza, Simagic, PXN, Cammus, Simucube, Asetek, plus custom `GT6Wheel.txt` rims & separate USB pedals/shifters); fixed `SDL2.dll` `SDL_HAPTIC_INFINITY` duration overflow, WGI blocking Xbox-mode wheel FFB, `DIERR_EFFECTPLAYING` sticky faults, desktop autocenter, `cellPadLddDataInsert` (`len=0/0x74` wheel menu drop), `cellPadLddRegisterController` `<4` port routing, `vusb_g27` byte 10 pedals-connected/stick-down bits, Port 0 latch isolation, and 128-button `PAD_WHEEL_LOG=1`; added missing SGX audio lift helpers (`spu_audio/audio_isa.{c,h}`, `spu_audio/audio_pm_kernel.c`) to the source tree; added C1 soft-knee audio limiting, per-channel NaN isolation, WASAPI underrun de-clicking, and fixed SPU EQ (`audeq5670`) NaN range rejection.
- **CPU / RSX performance (#47, #17):** Added SSE4.1+FMA zero-spill `a8dec1` vertex kernel (`GT6_A8DEC1_SSE=1`), 4-way FP memo, O(log N) texture LRU heap, SRV/feedback memoization, and rebuilt with a clean PGO profile.

## Low-end PCs

The port is limited by the CPU (the game's own threads, the SPU jobs and the draw submission), not by the graphics card, so a weaker GPU or a lower resolution helps less than one would expect. Frame rates are not promised; there is no measured number here. What can be done:

- **Launcher, Settings, "Low-end PC mode"** (off by default): turns anti-aliasing off (`GT6_AA=off`) and lengthens the audio buffer from 40 to 80 ms (`PS3_AUDIO_BUF_MS=80`), applied when the game starts. Cost: visible jagged edges and sound that arrives about 40 ms later. Benefit: the anti-aliasing pass is not done, and the sound runs dry less often on a busy CPU.
- **Resolution 720p** (Settings, resolution tiles; or F2 menu, Screen): the lightest picture. "1080p sharp", 1440p and 4K are drawn at that size for real and cost the graphics card more. The "handheld (UMPC) preset" button sets 720p, anti-aliasing off and full-screen start together.
- **Anti-aliasing** can be chosen alone in the same place (GPU filter, off, original SPU MLAA). The original SPU MLAA is the heaviest on the CPU.
- Close other programs, use the Windows "High performance" power plan, and on a laptop run on mains power. The game uses most cores for its SPU jobs.

Experimental switches, for people who start the game from a command prompt (set the variable first, then run `PLAY_GT6.bat`); they are not part of the launcher setting because their effect has not been shown to help on every PC:

- `PS3_USLEEP_BACKOFF_US=1000` (or `2000`): the game's short waits for SPU jobs keep a core at 100 % while they wait; with this they sleep after that many microseconds. It lowers CPU use and heat, and can lower the frame rate a little when a frame has no spare time. Off by default.
- `LD_PSO_PREWARM_THREADS=2` (default 6, 1 - 8): fewer threads that build graphics pipelines in the background. Less CPU competition on a 4-core CPU, but new tracks and effects can stutter for longer on the first visit.
- `LD_PRESENT_MAX_FPS=30` limits how often finished pictures are shown (30 - 120). It does not slow the game's own clock and does not make the CPU work less.
- `GT6_NATIVE_WHEEL=1` (alias `GT6_NATIVE_G27=1`) enables the experimental native virtual USB wheel HLE bridge built into official releases for Logitech (G25/G27/G29/G920/G923/DFGT/G PRO/RS50 `046d:c272`/`c268`) and non-Logitech DirectInput FFB wheels (Thrustmaster, Fanatec, Moza, Simagic, PXN, Cammus, Simucube, Asetek, or any `[vid:pid]` mapped in `GT6Wheel.txt`, including separate USB pedals/shifters; off by default, zero overhead when unset). Motor force feedback remains muted unless `GT6_NATIVE_WHEEL_TORQUE=EXPERIMENTAL` (or `GT6_NATIVE_G27_TORQUE=EXPERIMENTAL`) is also set (optional: `GT6_NATIVE_WHEEL_GAIN=30` for 0-100 % gain, `GT6_NATIVE_WHEEL_INVERT=1`, `GT6_NATIVE_WHEEL_TRACE=1`).

If you try these, please report your CPU, GPU and what changed in a new issue, with `logs\play_err.txt`.

## Build

[BUILD.md](BUILD.md) has the steps. In short: apply `patches/*.patch` to the `ps3recomp` submodule in number order, prepare `game\` from your own disc with the launcher's setup, lift `game\EMAIN.ELF` with ps3recomp's PPU lifter, then run `build_release.bat` and `build_launcher.bat`.

## Credits

- **[RPCS3](https://github.com/RPCS3/rpcs3)**, the PlayStation 3 emulator. The launcher uses its official build during the setup to decrypt the game's executable and one firmware module, and deletes it afterwards. The build turns its community patches for GT6 1.22 (AlexHaust, illusion and others) into the port's switches, and RPCS3's work on how the PS3 runs Gran Turismo 6 was the reference for this port.
- **[ps3recomp](https://github.com/sp00nznet/ps3recomp)** by sp00nznet: the static recompiler and runtime the port is built on.
- **[Project Tourline 5](https://github.com/mathewdouglas/Project-Tourline-5)** (Gran Turismo 5 static-recompilation PC port, MIT License): inspired several GT6-native engineering improvements, including SSE4.1 SPU integer helpers (`spu_codegen_helpers.h`), in-TU SPU indirect-branch dispatch & pure basic-block merging (`tools/spu_tour5_codegen.py`), topology-aware thread placement, inline small-DMA / striped lockline techniques, PC mouse menu pointer design, local `SHDS` shader warmup / dynamic shader direction, live F2 detail & render-only FPS pacing controls, and the open pure-C external upscaler / DLSS / Frame Generation plugin ABI (`include/rsx_upscale_plugin.h`). All GT6 implementations are adapted natively under the MIT License with gratitude.
- **[MABEC](https://github.com/Mabec-games/Gran-Turismo-6-PC)** (Gran Turismo 6 PC, a GT6 build for RPCS3): its LAN play without PSN - the hidden "lanmode" boot argument with the "LAN Room Sync Without PSN" patch by abowen and RPCS3's "Develop Settings" - is the base of the port's LAN mode; its notes also pointed to the "Looser Chase Camera" patch by Edo (the port's looser chase camera) and to the game's own way of setting credits. No code of it is used; the facts are, with thanks.
- **[Dear ImGui](https://github.com/ocornut/imgui)**: the in-game menu.
- **[Google Gemini](https://deepmind.google/technologies/gemini/) (Antigravity)**: reverse-engineering analysis, RSX/D3D12/SPU/FFB debugging, and patch engineering.

## License

- The port's own code and files are under the [MIT License](LICENSE).
- `third_party/imgui` (Dear ImGui) and the `ps3recomp` submodule keep their own MIT licenses. The release contains SDL2 (zlib license) and the Visual C++ runtime DLLs.
- RPCS3 is not part of this repository or its releases. The launcher downloads the official build during the setup and deletes it afterwards.
- `src/gt6_patches.inc` names game patches by the authors of their RPCS3 patches (AlexHaust, illusion and others); those patches are their work.
- The license does not cover the game or anything taken from it; those belong to Sony Interactive Entertainment and Polyphony Digital. This includes the recompiled game code inside the release exe.

---

## 한국어

**그란 투리스모 6**(PlayStation 3, Polyphony Digital / Sony Interactive Entertainment, 유럽판 디스크 **BCES01893**, 업데이트 **1.22**)의 Windows PC 네이티브 포트입니다.

- 게임의 PPU 코드를 [ps3recomp](https://github.com/sp00nznet/ps3recomp)로 C++로 정적 리컴파일했습니다. 에뮬레이터가 게임을 돌리지 않습니다.
- RSX 그래픽은 Direct3D 12로 그립니다.
- 런처가 사용자의 디스크에서 버튼 하나로 모든 것을 준비하고, 스스로 업데이트합니다.

> **게임은 포함되어 있지 않습니다.** 본인의 유럽판 디스크(BCES01893)가 필요합니다. 복호화된 ISO나 디스크에서 복사한 폴더로 준비해 주세요.
> 그란 투리스모 6과 그 안의 데이터 · 코드에 대한 모든 권리는 Sony Interactive Entertainment와 Polyphony Digital에 있습니다. 이 프로젝트는 비영리 팬 프로젝트이며 그들과 관계가 없고, 이 저장소에는 게임 데이터가 없습니다.

### 지원 범위

- **Windows 10 / 11 64비트 PC 전용입니다.** Steam Deck, 안드로이드, macOS, iOS, 리눅스는 지원하지 않으며 지원할 예정도 없습니다.
- **AVX2가 있는 CPU가 필요합니다:** 인텔 코어 4세대(2013년, Haswell) 이후 또는 AMD 라이젠 이후. 그보다 오래된 CPU(그리고 펜티엄 · 셀러론 · 아톰의 많은 모델)에서는 게임이 0xC000001D 오류로 멈춥니다. 런처가 설치를 시작하기 전에 확인합니다.
- **쾌적한 60 FPS 권장 사양:** **8코어 16스레드 이상 데스크톱 CPU 또는 고전력 APU** (예: Ryzen 7 8840U / Ryzen 9 5900HX 동급 이상). 15W 6코어 이하 초저전력 사무용 노트북(예: Ryzen 5 7430U)은 GT6의 동시 8~9스레드 및 6,000~15,000 드로우콜 부하에서 하드웨어 전력·클럭 한계에 걸리므로 **`최대 프레임 (각진 차체)` + 720p + `F2 → 프레임 레이트 30`** 설정을 권장합니다(15W 6코어 이하에서의 60 FPS는 지원 목표 밖입니다).
- **한 지역판만 지원합니다: 유럽판 디스크 BCES01893**과 공식 업데이트 1.22(런처가 받아 줍니다). 다른 지역판은 지원하지 않으며 지원할 예정도 없습니다.
- **프레임과 그래픽(차량 곡면) 선택:** 런처 **홈(게임 시작) 화면**에서 60 FPS 최우선 모드와 최고 곡면 모드를 클릭 한 번으로 골라 플레이할 수 있습니다(아래 [프레임 vs 차량 곡면 (SmoothMesh) 모드 안내](#프레임-vs-차량-곡면-smoothmesh-모드-안내) 참고).

### 프레임 vs 차량 곡면 (SmoothMesh) 모드 안내

그란 투리스모 6는 SPU 기반 가변 테셀레이션(**SmoothMesh**)으로 차체와 휠 아치의 곡면을 그립니다. 16대 혼잡 주행에서 최고 곡면을 강제하면 SPU·RSX 부하가 크게 올라가므로, **런처 홈 화면(플레이 버튼 바로 아래)**, **런처 → 설정 → 화면**, 또는 게임 안 **`F2 → 설정 → 화면`**에서 원하는 성향을 바로 고를 수 있습니다.

| 모드 | 그래픽(차량 곡면) | 프레임(성능) | 추천 대상 |
|---|---|---|---|
| **최대 프레임 (각진 차체)** | 이슈 #73 이전 고속 테셀레이션(휠 아치·차체 곡면이 다소 각져 보일 수 있음) | **전 구간 가장 높고 안정적인 60 FPS** — 16대 혼잡 구간에서도 SPU/드로우 부하 대폭 절감 | 그래픽보다 쾌적한 60 FPS 칼고정 플레이를 최우선하는 유저, 중·저사양 CPU |
| **자동 (프레임 우선)** | GT6 본래의 동적 SmoothMesh LOD(부하에 따라 자동 완화) | 높은 프레임과 자연스러운 곡면 전환 | 강제 고정 없이 자연스러운 가변 균형을 원하는 유저 |
| **쇼룸 최고 (기본)** | **쇼룸·차고·메뉴에서는 최고 곡면**, 실제 레이스 주행 중에는 동적 SmoothMesh LOD 적용 | 쇼룸 감상은 매끈하게, 실제 주행은 가볍고 쾌적하게 유지 | **대부분의 유저 (기본값)** — 쇼룸 그래픽과 주행 프레임 양립 |
| **항상 최고 (무거움)** | 16대 레이스 포함 모든 구간에서 최고 SmoothMesh 곡면 강제 | 혼잡 구간에서 SPU·RSX 부하 매우 높음(60 FPS 미만 드롭 가능) | 고사양 CPU에서 주행 중에도 최대 곡면 품질을 우선하는 유저 |

> **팁:** 16대 풀그리드 혼잡 구간에서 프레임 저하가 느껴지거나 쾌적한 60 FPS 플레이만 원하신다면, 런처 홈 화면 **플레이 버튼 바로 아래**에서 **`최대 프레임 (각진 차체)`**로 바꾸시면 바로 체감됩니다(게임 중에도 `F2 → 설정 → 화면`에서 실시간 변경 가능).

### 기능

- **원클릭 설치**(런처의 **설치** 페이지): 디스크 이미지나 디스크 폴더를 스스로 찾고(또는 직접 고르고) 디스크의 파일을 꺼냅니다. 게임의 공식 업데이트 1.01~1.22(약 12.5 GB)와 PS3 시스템 소프트웨어를 소니 서버에서, 공식 RPCS3 빌드를 RPCS3의 GitHub 릴리스에서 받습니다. 모두 설치하고 검사한 뒤(포트를 만든 원본 파일과 SHA-256 비교), 게임이 첫 실행 때 하는 업데이트 합치기까지 끝냅니다. RPCS3는 설치하는 동안 도구로만 쓰고 끝나면 지웁니다. 모든 과정은 보이지 않는 곳에서 진행되고 진행 바만 보입니다. 중간에 멈춰도 다시 시작하면 멈춘 곳부터 이어집니다.
- **게임 안 메뉴(F2):** 크레딧 고정, 커리어·라이선스 해제, PP 고정, **내 차 외형 무손상(안 찌그러짐)**(`F2 → 게임 · 해제`), **메뉴 PC 마우스 포인터**(`F2 → 설정`), 실시간 SmoothMesh·그림자·렌더 FPS 언락·SHDS·외부 업스케일러 설정(한국어·영어).
- **LAN 모드**(F2 메뉴의 네트워크): 게임 자체의 숨은 LAN 모드로 같은 네트워크의 PC끼리 대전합니다(PSN 필요 없음). **느슨한 추적 카메라**(F2 메뉴의 화면)와 그 두 값.
- **런처:** 설정(Full HD 등), 모드, 세이브 백업, 로그, 포트 자동 업데이트.
- **모드:** GT6 커리어 모드와 Spec II 모드를 한 번에 가져옵니다. 모드는 게임 데이터를 바꾸지 않고 게임이 먼저 읽게만 하므로, 끄면 바로 원래 게임입니다.
- **언어:** 영어와 한국어(Windows 언어를 따르거나 런처에서 선택).

### 받기와 설치

1. [Releases](https://github.com/PrimeTimerer/Project-Grand-Tourer-Advanced/releases) 페이지에서 최신 릴리스의 zip을 받아 빈 폴더에 풉니다. 설치하는 동안 약 45 GB의 여유 공간이 필요하고, 설치가 끝나면 약 29 GB를 씁니다.
2. `GT6 Launcher.exe`를 실행합니다. 게임 파일이 없으면 **설치** 페이지가 열립니다. 디스크를 스스로 찾고, 못 찾으면 ISO 파일이나 디스크 폴더를 고르세요. **설치 시작**을 누릅니다.
   - 받기는 인터넷 속도에 따라 다릅니다(100 Mbps에서 약 20분). 설치는 약 15분입니다.
   - 다른 창은 뜨지 않습니다. 그동안 다른 일을 하셔도 됩니다.
3. **플레이**를 누릅니다.

**처음 시작할 때:**
- 화면 조정(Screen Adjust)은 90%에서 시작합니다. 위쪽 방향을 길게 눌러 맞춘 뒤 결정하세요.
- 이름을 정하는 단계에서 Windows 입력 상자가 열립니다. 이름을 쓰고 Enter를 누르세요.
- 첫 주행은 브랜즈 해치의 트랙 데이입니다. 끝까지 달리면 메인 화면(My Home)이 나오고 세이브가 만들어집니다.

런처에는 소니의 키가 없습니다. 설치하는 동안 RPCS3가 게임의 실행 파일과 시스템 모듈 하나를 복호화하며, 그 과정의 어떤 것도 남기지 않고, 모든 결과를 포트를 만든 원본 파일의 해시와 맞춰 봅니다.

### 모드

**GT6 Career Mod (+ Spec II mod)** — 만든 사람 Lunard, Spec II Beta 7(Nenkai, TheAdmiester)을 바탕으로 Strato mod(Emivebe)와 Performance mod(Plunke)의 기능을 담았습니다.

1. 게임을 한 번 시작해 메인 화면(My Home)까지 가서 세이브를 만든 뒤 게임을 끕니다.
2. [GTPlanet 페이지](https://www.gtplanet.net/forum/downloads/gran-turismo-6-career-mod.7049/)에서 "GT6 Career mod ver. ….zip"을 받습니다.
3. 런처: **모드 → 압축 파일 가져오기…**로 그 zip을 고릅니다. Spec II와 커리어 모드가 올바른 순서로 켜집니다.

커리어 모드를 처음 쓸 때는 새 세이브로 시작하세요. 이 프로젝트는 다른 사람의 모드를 받거나, 함께 넣거나, 다시 올리지 않습니다.

### 업데이트

런처는 하루에 한 번 이 저장소의 릴리스를 확인합니다. 새 릴리스가 있으면 뒤에서 받아 두었다가 다음에 런처를 열 때 적용합니다. 게임 파일, 세이브, 설정, 모드는 그대로 남습니다.

### 최근 업데이트 (2026-12-23 ~ 2026-12-30, 패치 0212~0242)

- **패치 `0234`~`0242` — 순수 네이티브 60 FPS 프레임 안정화(Tourline-5 아키텍처 이식) · `#30` 큐브맵 정화 · `#101` DD 휠 진동 억제 · `#102` 일시정지 지터 고정 · `#107` DualSense Edge 진동 밸런스 · `#117` `L3+R3` 안내:**
  - **순수 네이티브 60 FPS 안정화 (`0234`~`0242`):** Project Tourline 5(MIT)의 프레임 안정화 방식을 이식해 `LD_SWAP_BUFFERS=4`, `RSX_DISPLAY_LOCK`(59.94↔60 Hz 미세 끊김 제거), `RSX_SCENE_PACE`, `RSX_SRV_FAST_DESC`·`RSX_TEX_SNAP_FAST`·`RSX_SHADER_WORKER_PRIO_RACE=lowest`, 쓰기 감시 추적·드로우 델타·그림자 캐시·AVX2 SmoothMesh·깜빡임 해소·멀티스레드 정점 스테이징·파이프라인 프레젠트 중첩과 **자동 디테일 (`GT6_AUTO_DETAIL_0242=1`, F2 → 화면 토글)**을 통합했습니다. 레이스 중 CPU/GPU 부하 상승 시 프레임 드롭 전에 원거리 SmoothMesh LOD → 백미러 1/2 → 그림자 순으로 선제 완화하고 여유가 생기면 원복합니다.
  - **차체 암부/반사 오류 수정 (`#30`, `LD_CUBE_BORDER_0241=1`):** `unit=11` `8×8` 경계 스위즐 `fmt=0x9A` 반사 큐브맵의 `NaN`/`±Inf` FP16 텍셀을 정화합니다(실기 로그에서 `+Inf` 텍셀 포착 확인).
  - **다이렉트 드라이브 휠 정지 진동 억제 (`#101`, `GT6_NATIVE_WHEEL_ANTI_OSC_0241=1`):** 게스트 힘만 선평활화하고 무지연 점성 댐핑과 정지 `default_spring` 데드밴드·게인 상한을 적용했습니다.
  - **일시정지 화면 지터 고정 (`#102`, `LD_PAUSE_JITTER_FIX_0239=1`):** 일시정지 중 카메라가 정지한 프레임에서 Halton 지터를 고정해 화면 흔들림을 막습니다.
  - **DualSense Edge 진동 밸런스 (`#107`, `PAD_PS5_EDGE_RUMBLE_0241=1`):** 연석 소형 모터 출력(`0x3000 → 0x6000`)을 높이고 대형 모터 데드밴드(`12 → 32`)·`x^2 * 65%` 곡선 및 잔여 바닥값 제거를 적용했습니다.
  - **패드 메뉴 단축키 안내 (`#117`):** F2 메뉴 배너·닫기 버튼·하단에 `L3+R3` 단축키 안내를 추가했습니다.
- **패치 `0233` — DLAA Pre-HUD 선명화 · 레이스/리플레이 시작 파이프라인 `display=1` 스킵 수정 · 포토모드 리드백 전 GPU AA (`#102`):**
  - **DLAA Pre-HUD 합성 (`LD_UPSCALE_PRE_HUD_DLAA_0233=1`, 기본 ON, 롤백 `=0`):** `RSX_UPSCALE_DLAA`(`mode=1`, 4K 창 내 1440p DLAA 포함)에서도 3D 톤맵 직후 1:1 DLAA를 평가하고 2D HUD/OSD를 번짐 없이 후합성합니다.
  - **레이스/리플레이 시작·되감기 `display=1` 스킵 수정 (`LD_UPSCALE_PRE_HUD_PIPE_0233=1`, 기본 ON, 롤백 `=0`):** GT6가 첫 `flip` 이전에 `display=0`과 `display=1`을 연속 렌더링하는 파이프라인 버스트에서도 두 3D 씬을 모두 `ld_hud230[id]`에 캡처하고 가짜 DLSS 이력 초기화(`cut`) 없이 순서대로 표시·통지합니다.
  - **포토모드 리드백 전 GPU AA (`LD_UPSCALE_PHOTO_AA_0233=1`, 기본 ON, 롤백 `=0`):** `LD_GPU_AA=1`일 때 포토모드 `64x64` 타일 리드백 직전에 업스케일 디스플레이 표면에 완료-표면 GPU AA를 세대당 1회 적용합니다(단, `1.0x` 세로 배율의 GT6 4×2 Bayer 디더 완전 제거는 2.0× 세로 슈퍼샘플링이 동작하는 `LD_UPSCALE_PHOTO_0229=1` 권장).
- **패치 `0232` — DualSense Edge 개선 진동 에뮬레이션(`#107`) 및 서브메뉴 마우스 포커스 안정화(`#94`):**
  - **DualSense Edge 개선 진동(`#107`):** 동봉 SDL2 `2.32.10`이 DualSense Edge USB 펌웨어(`0200`/`0217`)를 `0x0224` 미만으로 오판해 이진 ON/OFF 구형 진동(`ucEnableBits1 |= 0x01`)을 보내던 `SDL#13771` 문제를 우회해 `SDL_GameControllerSendEffect()`로 47바이트 `DS5EffectsState_t`(`ucEnableBits3 = 0x04` 개선 진동 에뮬레이션, `ucEnableBits1 = 0x02`)을 직접 전송하고 고주파 소형 모터 출력(`0x3000` 기본)을 복구했습니다(`PAD_PS5_EDGE_EFFECT_0232=1` 기본 ON, 롤백 `=0`; 일반 DualSense `054C:0CE6` 무영향, 오프라인 단위 검증 통과·실기 확인 대기).
  - **서브메뉴 마우스 포커스 안정화(`#94`):** 탭 중 커서 방향이 바뀌어도 가짜 포커스 이동·진동이 발생하지 않도록 원본 게스트 사각형(`tap_from_raw`)으로 비교하고, 단기 이동 의도 EMA 평활화·세로 막힘 시 무단 가로 점프 차단·클릭 시 48px 이내 포커스 유지·크기/Y축이 다른 타일(차고→차량 설정, 차량 목록, 라이선스 등) 세로/가로 스윕 중 교차축 튐 억제를 추가했습니다(`GT6_MOUSE_SUBMENU_0232=1` 기본 ON, 롤백 `=0`; 오프라인 매트릭스·상태머신 검증 통과·실기 확인 대기).

- **패치 `0231` — 업스케일러 `display=2` Pre-HUD 수정 · 3D 차고 정적 안정화 · 포토모드 전체 생명주기 우회(`#102`) · 설치 4단계 `--headless` 재시도(`#104`) · 표면/깊이 VRAM 회수(`#115`) · `#30`/`#96` 진단 보강:**
  - **Pre-HUD 트리플 버퍼 `display=2` 수정 (`#102`):** `display=2`(`0:0xCC0000`)의 패딩 클립 `1536x1408`을 `1440x1080` 톤맵 패스로 정상 인식하도록 수정해 3프레임마다 발생하던 20 Hz HUD/ReShade 깜빡임과 DLSS 이력 초기화를 제거했습니다(`LD_UPSCALE_PRE_HUD_0230=1` 기본 켜짐, `=0` 복귀; WARP Debug 6/6 프레임 스킵 0·이력 초기화 0 검증).
  - **3D 차고/쇼룸 정적 안정화 (`#102`):** 레이스 카메라가 동작하지 않는 3D 차고/쇼룸에서 지터와 모션 벡터를 자동으로 0으로 고정하고 진입/이탈 경계에만 1회 컷을 발행합니다(`LD_UPSCALE_GARAGE_0231=1` 기본 켜짐, `=0` 복귀; 주행 재투영 모션 벡터 유지).
  - **포토모드 전체 생명주기 자동 우회 (`#102`):** `GTRender::PhotoCapture` 진입·타일/스티치(`this+0x78`)·완료·중단 소멸자 6곳을 훅킹해 RSX 플러시와 최종 스티치 패스까지 끊김 없이 우회를 유지합니다(`LD_UPSCALE_PHOTO_AUTO_0230=1`, `=0` 복귀; 네이티브 4K RT 사진 세션은 시작 전 `LD_UPSCALE_PHOTO_0229=1` 유지).
  - **설치 4단계 `--headless` 자동 재시도 (`#104`):** RPCS3 `--no-gui`가 조기 종료·시간 초과하거나 Qt `0xC0000409`로 충돌할 때 `SetupAgent.Key()`와 `Decrypt()`도 자동으로 `--headless`로 재시도하도록 보강했습니다.
  - **표면 및 깊이 버퍼 VRAM 자동 회수 (`#115`):** 장시간 미사용 및 `guard_dead` 오프스크린 색상/깊이 버퍼를 5초 주기 VRAM 틱과 512 슬롯 포화 시 자동 회수하고(표시 버퍼·활성 타깃 보호), 종료 시 보조 버퍼 누수를 정리하며 `[vram]` 로그에 `surf=.../512 z=.../512 srec=... zrec=...`를 출력합니다(`LD_SURF_RECLAIM_0231=1` 기본 켜짐, `=0` 복귀; WARP Debug 표면 600 + 깊이 600 회수·COM 누수 0 검증).
  - **`#30`/`#96` 무부하 진단 스위치:** 트랙 전용 암부 격리용 옵트인 스위치(`LD_CUBE11_WHITE_0231=1`, `LD_CUBE14_BLACK_0231=1`)와 Results 배경 `0:0FFFFDC0` 드로우의 F11 `clip231`/`col0_231` 필드를 추가했습니다.
- **패치 `0230` — 동일 표시 주소 표면 소유권(`#96`) · HUD 이전 업스케일러 평가 · 포토모드 타일 자동 우회 · 기본 모션 벡터(`#102`):**
  - **동일 표시 주소 최신 표면 선택 (`#96`):** 부분 클리어 또는 UI 블렌딩 직전에 동일 표시 메모리를 덮는 서로 다른 크기의 표면 중 최신 호환 표면을 선택하도록 수정하고(`LD_POSTRACE_BG_0230=1` 기본 켜짐, `=0` 복귀; `LD_DISPLAY_ALIAS_0229` 독립 유지), F11 덤프(`LD_FLAG_DUMP_HOTKEY=1`, `LD_FLAG_DUMP_LIMIT=2048`)에 직전 합성·표면 소유권·클리어 마스크 진단을 추가했습니다. 깃발 뒤 트랙명과 Results 리플레이 배경의 완전 해결 여부는 실기 확인 대상입니다.
  - **3D 톤맵 직후 Pre-HUD 업스케일러 평가 (`#102`):** 인식된 3D 톤맵 패스 직후에 외부 업스케일러 평가를 실행하고, 이후 변경된 2D HUD/UI 픽셀을 시간 이력에 섞지 않고 합성합니다(1플립 지연 HUD 포함, `LD_UPSCALE_PRE_HUD_0230=1` 기본 켜짐, `=0` 복귀; DLAA·프레임 생성·미인식 경계는 기존 표시 경로 유지). 모든 모드에서의 실기 DLSS 텍스트 무잔상 여부는 실기 확인 대상입니다.
  - **포토모드 타일 자동 우회 및 모션 벡터 기본 활성화 (`#102`):** PhotoCapture 타일 블록 신호로 태그된 타일의 지터·업스케일러 평가를 일시 중지하고 주행 복귀 시 이력을 리셋합니다(`LD_UPSCALE_PHOTO_AUTO_0230=1` 기본 켜짐, `=0` 복귀). 자동 우회는 실행 중 기존 렌더 타깃을 유지하므로 저해상도로 시작한 세션의 네이티브 4K 일치는 보장하지 않으며, 전용 사진 세션은 시작 전 `LD_UPSCALE_PHOTO_0229=1` 강제 우회를 계속 사용할 수 있습니다. 외부 업스케일러 활성 시 모션 벡터가 기본 켜지며 명시적 `RSX_MV=0`이 우선합니다(외부 업스케일러 미사용 시 비활성).
- **패치 `0229` — 표시 앨리어스 · 반사 큐브맵 sRGB · 업스케일러 카메라 래치/사진 우회 · 범용 서브메뉴 마우스 · DualSense Edge 진동 · UI 스텐실 · 저사양 동기화 (`#104`, `#96`, `#30`, `#102`, `#94`, `#107`, `#112`, `#113`):**
  - **설치 Step 4 실행 파일 준비 진단 (`#104`):** `launcher/SetupRun.cs`에서 Windows 종료 코드 조회 실패와 `exit=0` 이후 `EMAIN.ELF` 검증 실패를 분리해 `executable:` 요약 줄로 구분 보고합니다(출력 파일 필수 검증 유지).
  - **레이스 후 표시 앨리어스 보정 및 F11 전송 진단 (`#96`):** 동일 표시 주소의 패딩 뷰와 가시 뷰 전환 시 배경 손실을 보정하고(`LD_DISPLAY_ALIAS_0229=1`, `=0` 복귀), F11 덤프(`LD_FLAG_DUMP_HOTKEY=1`, `LD_FLAG_DUMP_LIMIT=2048`) 헤더에 표시 전송 최초 24건과 `truncated` 여부를 기록합니다. 서로 다른 플립 버퍼 간 전송 여부는 실기 확인 대상입니다.
  - **반사 큐브맵 sRGB 필터링 순서 수정 (`#30`):** 적격 감마 RGBA8 렌더타깃 큐브맵이 필터링 전에 GPU sRGB 디코드를 거치도록 수정했습니다(`LD_CUBE_SRGB_0229=1`, `=0` 복귀). 512 드로우 이후 패스와 차체 암부 전반은 실기 확인 대상입니다.
  - **외부 업스케일러 카메라 래치 및 사진 세션 우회 (`#102`):** 동시 카메라 제출을 동기화해 깊이 패스에 대응하는 기본 카메라 포즈를 보관하고(`LD_UPSCALE_CAM_LATCH_0229=1`, `=0` 복귀), 타일 포토모드 전용으로 시작 전 설정하는 세션 전체 외부 업스케일러 우회(`LD_UPSCALE_PHOTO_0229=1`, 해제 또는 `0` 후 재시작으로 복귀)를 추가했습니다.
  - **일반 서브메뉴 범용 마우스 포커스 (`#94`):** My Home 외 가로·세로 리스트 및 그리드의 소형 포커스 박스에 라벨·간격 여유와 차단 방향 홀드를 확대 적용했습니다(`GT6_MOUSE_GENERAL_0229=1`, `=0` 복귀; My Home은 `GT6_MOUSE_MYHOME_0226` 독립 유지; 모의 매트릭스 `891/891` 통과).
  - **DualSense Edge 진동 감쇠 (`#107`):** Edge(`0x0DF2`) 전용 대형 모터 데드존(기본 `12`, `PAD_PS5_EDGE_LARGE_DEADZONE_0229`)과 약 1.5승 저역 감쇠(`PAD_PS5_EDGE_RUMBLE_0229=1`, `=0` 복귀)를 추가했습니다(일반 DualSense `0x0CE6` 전 구간 불변, 선택적 소형 채널 테스트 `PAD_PS5_EDGE_SMALL_LEVEL` / `PAD_PS5_EDGE_SMALL_SCALE_0229`).
  - **반투명 UI 스텐실 부분 갱신 (`#112`):** UI 텍스트/오버레이의 패킹된 깊이·스텐실 갱신 영역을 누적해 필요한 영역만 갱신하고 `AAFF` 매핑을 단축했습니다(`LD_UI_STENCIL_0229=1`, `=0` 복귀; 합성 GPU 작업 그룹 `14,004 → 510`, 매핑 CPU 사이클 중앙값 `-78.1%`).
  - **저사양 모드 동기화 정책 (`#113`):** 30 FPS 제한이 꺼진 상태에서 저사양 PC 모드가 강제로 VSync를 끄지 않도록 수정했습니다(`GT6_LOWEND_SYNC_0229=1`, `=0` 복귀; 30 FPS 제한·AA 끄기·80 ms 오디오 버퍼 유지). 메인 메뉴 배경 구체와 트랙 로딩 오디오 끊김은 추가 확인 중입니다.
- **패치 `0224`~`0228` — 오프라인 드라이버 이름 · UTF-8 셋업 콘솔 격리 · My Home 마우스 · 24 KB 셰이더 프리시드 · `PS3_QUIET` 수정 (`#111`, `#103`, `#94`):**
  - `F2 → 설정 → 네트워크`에 오프라인 1P 드라이버 이름(최대 31바이트 UTF-8, 멀티바이트/IME 입력 및 저장 재시도 포함, `#111`)을 추가하고, 런처 자체 임시 콘솔의 CP `65001 → 437` 전환 및 진단 필드(`conAlloc`/`conCPBefore`/`conCPAfter`/`conCPState`, `#103`)를 반영했습니다.
  - My Home 첫 열 라벨 히트박스와 수평 이동(`GT6_MOUSE_HORIZ_0225`, `GT6_MOUSE_MYHOME_0226`), 24 KB 레이스 픽셀 셰이더 4종 O(1) 프리시드(`LD_SHADER_HINTS_0225`), 리다이렉트 `stderr` `PS3_QUIET=1` 수정 및 F11 `scanout_ea` 진단을 반영했습니다.
- **패치 `0223` — 깃발 로고 내부 색상 수정, 비인접 SRV 캐시, RT 덤프 텔레메트리 및 인라인 AVX2 컬링 (`#108`, `#96`):**
  - **깃발 로고 내부 바래짐 수정 (`#108`):** `rsx_fp_decompiler.c`의 `_rsx_divsq`가 `FP_OUT_SAT` 없는 `OP_DIVSQ`에서 `ddx/ddy == 0`(`n != 0`)일 때 `0.0` 대신 부호 있는 `±1e18`(±65504 클램프)을 반환하도록 수정해, 안티앨리어싱 경계와 `n == 0` 동작을 유지하면서 로고 내부 선명한 색상을 복원했습니다 (`test_flag_logo_108.c` WARP 디버그 통과, `test_fp_decompiler.c` `103/103`).
  - **렌더 타깃 덤프 텔레메트리 (`#96`):** 결과 화면 합성 패스의 디스플레이 버퍼/서피스 앨리어싱 추적을 위해 `rsx_live_draw.c` F11 `flag_frame_*.txt` 덤프에 드로우별 `rt_ea=%08X tgt=%u`를 추가했습니다.
  - **비인접 256엔트리 SRV 캐시 및 `[rsx-0222]` 텔레메트리:** `rsx_material_0222.h`의 256엔트리 비인접 SRV 캐시(`LD_RSX_SRV_CACHE_0222=1`, 기본 켜짐, `=0` 복귀)를 독립 `srv_generation` 무효화(링 리셋 시 2048엔트리 Material/PSO 인덱스 보존)와 함께 `srv_table()`에 연결하고, `rsx_ww_note_write()` 비트맵 훅, `LD_WW_BITMAP_0222=2` `bm_missed` 섀도우 감사 및 5초 `[rsx-0222]` 텔레메트리를 추가했습니다.
  - **라이브 인라인 AVX2 컬링 (`GT6_NATIVE_SPU_0222`):** 8삼각형 AVX2 행렬식 커널을 `gt6_native_cull_13d20` 루프에 직접 인라인(`1.223x` 전체 루프 가속, `R3_DIFFS=0 BYTE_DIFFS=0`)하고 `[gt6-ck]` 섀도우 텔레메트리를 추가했습니다.

- **패치 `0222` — Phase 0 · 1 · 2 기반 (무회귀 4단계 검증 게이트 · SYSRV · DXC 선행 큐잉 · Material 인덱스 · Write-Watch 비트맵 · 2W 프론트엔드 · CarKeep · AVX2 컬링):**
  - 상태/PGO/셰이더 회귀를 차단하는 4단계 자동 검증 게이트(`tools/verify_release_gate.py`)와 `check_nv40_resets.py`를 추가했습니다.
  - `spu_channels.c`의 `GT6_SYSRV_LIFT` `0x029EC`(`stop 0x101`) 종료 처리를 수정(옵트인 유지)하고, 캐시라인 정렬 `SPU_DMA_FAST_0222` 게이트(기본 켜짐, `=0` 복귀) 및 서브 ms `usleep` 스핀 `_mm_pause()`(`SYS_USLEEP_PAUSE_0222`, 기본 켜짐)를 추가했습니다.
  - `rsx_priority_0217.h`에 충돌 없는 O(1) 조회 테이블과 `LD_SHADER_PRIORITY_PRESEED_0222`(기본 켜짐)를 추가해 반복 핫 PSO를 첫 조우 즉시 비동기 대기열 선두로 올립니다.
  - `rsx_live_draw.c`에 모듈형 RSX 프론트엔드 훅을 연결했습니다: `LD_RSX_MATERIAL_0222` 2048엔트리 파이프라인/SRV 인덱스(기본 켜짐, 선형 탐색 대비 `22.34x`), `LD_VCONST_DIRTY_0222` 중복 업로드 생략(기본 켜짐), `LD_WW_BITMAP_0222` 8 KB 무잠금 비트맵(기본 `0` 꺼짐 / `=2` 섀도우 감사 / `=1` 활성, `LD_WW_KEPT_SKIP_0222=1` `RSX_KEPT_EA` 제외 포함), `rsx_frontend_0222.h` 2워커 청크 디스패처(기본 `0` 옵트인).
  - Phase 2 기반 `gt6_carkeep_0222.h`(`GT6_CAR_KEEP_0222`, 기본 `0` / `=2` 패리티 / `=1` 활성, `0x13D20` 연동)와 비트 완전 일치 8삼각형 AVX2 행렬식 커널(`1.31x`, `BIT_DIFFS=0`)을 추가했고, `test_priority_0217.c`·`test_rsx_0219_resize_overlay_sync.c` 독립 빌드 스텁을 보완했습니다.

- **패치 `0221` — 헤드리스 PKG 폴백 · 복호화 보강 · 라이브 레이싱 DLSS 카메라 우선순위 · DualSense Edge 진동 · 마우스 세로 이동 · MRT 마스크 초기화 (`#104`, `#103`, `#102`, `#107`, `#94`, `#96`):**
  - **헤드리스 패키지 설치 폴백(`#104`):** GUI PKG 대화상자가 열리지 않거나 조기 종료될 때(Wine 환경 등) `PackageEvidence` 검증과 `RPCS3.log` 꼬리 기록을 포함해 `--headless --installpkg`로 자동 재시도합니다.
  - **셋업 복호화 입력 보강(`#103`):** `StreamWriter.Dispose()`가 뒤에 붙이던 3바이트 UTF-8 BOM을 `WritePipeInputAndClose`로 제거하고, `CONIN$` 모드를 `ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT`으로 고정(버퍼 플러시 및 `MapVirtualKeyW` 스캔 코드 포함)했으며 비민감 진단값(`valid`, `keyLen`, `conCP`, `conMode`, `conLeft`)을 추가했습니다.
  - **라이브 레이싱 DLSS 카메라 우선순위(`#102`):** 같은 프레임 시퀀스에서 `glare_site`(`0x008C9900`, `prio=1`) 메인 씬 카메라가 `PassAddLight::render`(`0x008D1278`, `prio=0`) 보조 패스 카메라보다 우선하도록 개선했습니다(`LD_UPSCALE_CAM_PRIO_0221=1` 기본 켜짐, `diag218`에 `cam_upgrades=` 추가).
  - **DualSense Edge 진동 수정(`#107`):** SDL `< 3.4.0`(번들 SDL2 `2.32.10`)에서 `SDL#13771` 상시 진동 버그가 있는 DualSense Edge(`0x054C:0x0DF2`)의 소형 모터(`hi=0`)를 비활성화하되 대형 모터 충격과 일반 DualSense(`0x0CE6`)는 유지합니다(`PAD_PS5_EDGE_SMALL_LEVEL`로 재정의 가능).
  - **마이 홈 마우스 세로 이동(`#94`) · `TARGET_1` MRT 마스크 초기화(`#96`):** 이동 방향 기반 `choose_step_dir()`로 1080p–4K 열 간격 근처 세로 이동 오류를 수정하고 `rsx_dispatch_init()`에 `M_MRT_COLOR_MASK = 0x0000FFF0u` 기본값을 설정했습니다.

- **패치 `0220` — 외부 업스케일러 / DLSS용 실제 깊이 + 카메라 역투영 서브픽셀 모션 벡터 (`#102`):**
  - GT6의 실시간 3D `View`(`0x1706`) 및 `Proj`(`0x1701`) 행렬을 게스트 메모리에서 캡처해(`gt6_upscale_cam_0220.h`) 실제 카메라 역투영 서브픽셀 모션 벡터를 외부 업스케일러에 전달합니다(`LD_UPSCALE_MV_MODE_0220=reproj|zero|block`, 카메라·깊이 가용 시 기본 `reproj`). 이를 통해 8×8 컬러 블록 매칭으로 발생하던 원거리 건물 "아지랑이(heat haze)" 흔들림을 제거했습니다.

- **패치 `0219` — 창 리사이즈 크래시 · UTF-8 BOM 복호화 · 마우스 좌표 · DualSense · Simagic · 셰이더 수정 (`#103`, `#106`, `#94`, `#107`, `#105`, `#30`, `#96`, `#71`):**
  - **Windows UTF-8 환경 복호화(`#103`):** `CP=65001` 환경에서 `.NET 4.8` `StandardInput`이 32자리 KLIC 앞에 3바이트 UTF-8 BOM을 붙여 RPCS3가 거부하던(`code 4`) 문제를 원시 ASCII 무-BOM 파이프 전송으로 해결했습니다.
  - **창 크기 변경 크래시(`#106`):** `ld_backbuffer_follow()`의 백버퍼 RTV를 동기 직접 생성으로 변경하고 ImGui 폰트 아틀라스 업로드를 전용 Direct 커맨드 큐(`g_texQueue`)로 분리해 `LD_REC_THREAD=1` + `LD_REC_OVERLAY_ASYNC=1` 환경의 리사이즈/최대화 시 `nvwgf2umx.dll` `0xC0000005` 크래시를 제거했습니다.
  - **메뉴 마우스 내비게이션(`#94`):** 하드코딩된 `1920×1080` 대신 GT6 실제 게스트 UI 캔버스(`0x0166D384`/`0x0166D380`, 아나모픽 `1440×1080`·`1280×720`)와 레터박스/필러박스 화면 영역을 동적 매핑하고 열 간격 핑퐁과 패드 보고 길이를 수정했습니다.
  - **DualSense 진동·후면 패들(`#107`), Simagic P1000 페달(`#105`), 패드 감마(`#71`):** PS5 VCM 소형 모터 상시 진동 완화(`PAD_PS5_RUMBLE_0219=1` 기본 켜짐) 및 DualSense Edge 후면 패들(`PADDLE1..4`) 지원, Simagic 단독 페달 aux 인식 및 `GT6Wheel.txt` 축 0 충돌 방지, 패드 감마 하한 완화(`0.20`, 슬라이더 `0.25`)를 반영했습니다.
  - **HDR 마스크 클리어 · 타깃 B 마스크 · F11 덤프 확장 (`#96`, `#108`):** `R16G16B16A16_FLOAT`(`0x0B`)·`X8R8G8B8`(`0x05`) 마스크 클리어 지원과 단일 타깃 B `M_COLOR_MASK_MRT`, `LD_FLAG_DUMP_LIMIT`(기본 `512`)을 추가했습니다.
- **런처 복호화 · 펌웨어 설치 진단 및 폴백 (`#103`, `#104`, 패치 `0218`):**
  - EMAIN 복호화 임시 경로를 `_setup/key`에서 `_setup/stage`로 변경해 민감어 마스킹이 오류 경로를 가리지 않도록 수정하고, 콘솔 키 입력을 유니코드 `KEY_EVENT_RECORD` 선행 버퍼링 방식으로 교체했으며 실패 시 정제된 `CONOUT$` 출력 진단 로그를 남깁니다.
  - GUI 펌웨어 설치가 창 없이 종료될 때 `--headless --installfw` 자동 재시도와 `RPCS3.log` 진단 출력을 추가했습니다(`0217` 펌웨어 감지 개선 포함).
- **Fanatec FFB 페어링 및 외부 업스케일러 지터 정합 (`#101`, `#102`, 패치 `0218`):**
  - `GT6_NATIVE_WHEEL_TORQUE=EXPERIMENTAL`을 켰을 때도 Fanatec `8/108/1` 입력·페달(4번 축 브레이크 포함) 페어링을 유지하고, 기본 인터페이스에 햅틱이 없으면 동반 `12/63/4` 인터페이스로 FFB를 연결하도록 수정했습니다(`PAD_FANATEC_FFB_0218=1` 기본 켜짐).
  - 외부 업스케일러(DLSS 등) 프레임 지터를 활성 3D 씬 타깃의 깊이 테스트 통과 `M_DEPTH_WRITE=0` 패스까지 확대 적용했습니다(`LD_UPSCALE_JITTER_DREAD_0218=1` 기본 켜짐, `LD_UPSCALE_JITTER_SIGN_0218=-1` 부호 전환, `LD_UPSCALE_DIAG_0218=1` 진단 및 `0217`의 `LD_UPSCALE_STABLE_0217=1` 안정화 폴백 지원).
- **반복 셰이더 우선 컴파일 · 유휴 DXC 준비 · 최신 `0218` PGO (패치 `0212`~`0218`):**
  - 유휴 구간 DXC 셰이더 사전 준비(`0212`), 반복 셰이더 우선 큐잉(`0217`), 휠·페달 브리지 보강(`0212`–`0215`), 그리고 최종 `0218` 소스 기준으로 새로 수집한 Clang PGO 프로필을 반영했습니다.

### 이전 업데이트 (2026-12-18 ~ 2026-12-23, 패치 0178~0211)

- **RSX 정점 풀 · 인덱스 · SmoothMesh · SPU 대규모 최적화 (패치 `0178`~`0210` + 최신 `0210` PGO):**
  - **16비트 인덱스 및 정점 풀 패킹 (`LD_INDEX16_0195`, `LD_PULL_PACK_0201..0204`, `LD_PULL_GAP_0205`, `LD_PULL_RING_0207`, `LD_PULL_WIDE_0207/0208`, `LD_INDEX_RESIDENT_0209`):** 실주행 인덱스 버퍼 링 대역폭을 약 **52%**, CPU 정점 증인 복사를 약 **85%** 절감했습니다(우회율 약 `93%`, 링 대기 0건). 신규 `0210` 실험 스위치는 모두 기본 꺼짐(옵트인)을 유지합니다.
  - **SPU · PPU 고속화 (`SPU_CODE_RANGE_0195`, `SPU_GET4_0199`, `SPU_PUT4_0205`, `GT6_REQ_SCAN_0203`, `PPU_CAS_NOTIFY_0204`, `PPU_RESV_RELEASE_0207`, `args195_img224/236/249`):** SPU 오버레이 코드 페이지 재구축을 약 **92%**, PPU 예약 재시도를 약 **96%** 줄였고, SmoothMesh AVX2(BE38·윈도우·경계·스트림) 가속을 반영했습니다.
  - **안정성 및 호환성 수정 (`#93`, `#76`, `#30`, 패치 `0198`):** `#93` SPU DMA 반복 정체(`SPU_DMA_CLOCK/PROGRESS/OWNER_0198`), `#76` Windows SDK `dxcompiler.dll` 자동 탐색 및 FXC 안전 폴백(`RSX_DXC_LOADER_0198`), 마스크 컬러 클리어(`LD_MASKED_CLEAR_0198`)·초기 큐브맵(`LD_CUBE_FIRST_FILL_0198`), 메뉴 마우스 포커스 보호를 반영했습니다.
  - **실주행 회귀 차단 (`패치 0211`):** 실측 검증에서 HALT 기상 지연(`35.5 → 122.5 ms`) 및 첫 부팅 DXC 셰이더 재컴파일 폭풍을 유발한 `GCM_HALT_POLL_0199`, `GCM_HALT_ACK_0202`, `LD_DXC_PREPARE_0198` 3종을 기본 꺼짐(옵트인)으로 전환해 `0193` 대비 `p95`/`p99`/`>20ms` 프레임 지연을 모두 개선했습니다.

### 이전 업데이트 (2026-12-16 ~ 2026-12-18, 패치 0164~0177)

- **ESC 종료 확인창 수정(#86) 및 선택형 패드 입력 커브(#71 / PR #90, 패치 `0177`):**
  - GT6 실제 게임 창 백엔드(`rsx_null_backend.c`)에 ESC 종료 확인창과 `PS3_ESC_QUIT`(`confirm` 기본 / `off` / `instant`) 정책을 반영해 전체 화면·창 모드 모두에서 실수로 바로 꺼지는 문제를 수정했습니다.
  - F2 메뉴에 **입력 (`F2 → 입력`)** 탭을 추가했습니다(**not-brz** 님의 PR #90 반영): L2/R2 트리거 데드존·감마·최대 지점·브레이크 상한, 좌스틱 조향 데드존·감마·스무딩과 실시간 입력/커브 그래프를 제공합니다. **기본 꺼짐(순정 GT6 1:1 패스스루, 네이티브 휠 LDD 미영향).**
  - F2 메뉴에 **물리 (`F2 → 물리`)** 탭을 추가했습니다(**not-brz** 님의 PR #91 반영): 원본 스냅샷 기반 스프링(차고 유지)·안티롤바·댐퍼·타이어 그립·사이드월 강성 실시간 조절을 제공합니다. **기본 꺼짐(미사용 시 오버헤드 0)이며 LAN 모드에서는 자동 비활성화됩니다.**
  - 외부 업스케일러 플러그인 진단 강화(#92): `nvngx_dlss.dll`의 이름만 바꾼 경우 F2 화면과 로그에서 ABI v1 브리지 DLL(`rsx_upscale_plugin_query_v1`) 필요 안내를 명확히 표시합니다.
- **16대 혼잡 구간 60 FPS RSX · D3D12 · SPU 대폭 개선 (패치 `0164`~`0176`):**
  - **DXC Shader Model 6 (`RSX_DXC_FAST`, 기본 켜짐)** 및 FXC 자동 폴백을 도입해 RSX 셰이더를 SM6 DXIL로 컴파일하고(콜드 컴파일 약 1.78배 단축), 시작 시 로컬 `EMAIN.ELF`의 내장 `SHDS` 셰이더 번들을 백그라운드 스캔하는 **디스크 셰이더 사전 준비 (`SHDS`, 기본 켜짐)**로 첫 주행 끊김을 줄였습니다.
  - **`b6` 동적 프래그먼트 상수 (`LD_FP_DYN_B6`, 기본 켜짐):** 알파 테스트·포그·감마·마스크 등 가변 상태를 동적 상수로 넘겨 HLSL 셰이더 변형 수를 최대 **12배** 줄이고 레이스 중 PSO 생성 스파이크를 대폭 완화했습니다.
  - **활성 레지스터 정점 캐시(`0176`), `O(sub)` Write-Watch 및 공간 바인딩/VP/PSO 캐시(`0164`~`0172`):** 실제 활성 정점 슬롯만 검증하고 Write-Watch·텍스처/샘플러·드로우 링·GCM HALT 지연을 줄여 실제 1080p 16대 혼잡(인디애나폴리스·스파) 기준 신선한 멀티트랙 PGO로 평균 `59.5+ FPS` 수준까지 끌어올렸습니다.
  - **SPU SIMD 및 코드젠 가속 (`0176` + `tools/spu_tour5_codegen.py`):** **Project Tourline 5**(MIT 라이선스)에서 영감을 받아 SSE4.1 SPU 정수 헬퍼와 TU 내 간접분기 디스패치·베이직블록 병합을 GT6 전용으로 적용했습니다.
- **내 차 외형 무손상 (`F2 → 게임 · 해제 → 차체 외형 보호`):** 벽이나 다른 차와 부딪혀도 **내 차만** 찌그러짐·도장 긁힘·범퍼 이탈을 막아 줍니다(AI 차량은 정상 손상, 충돌 물리 유지; 켜는 순간 기존 외형 손상도 실시간 복구).
- **메뉴 PC 마우스 포인터 (`F2 → 설정 → 메뉴에서 PC 마우스 포인터 사용`):** GT6 메뉴에서 PC 마우스 커서로 직접 이동하고 좌클릭(× 선택)·우클릭(○ 취소)할 수 있습니다(패드·키보드 입력 시 즉시 원래 포커스 복귀).
- **F2 실시간 화면 제어 및 오픈 업스케일러 ABI v1:** 실시간 그림자 품질(`기본 100%` / `끄기`), 렌더 전용 프레임 언락(`60`/`30`/`90`/`120`/`144`/`무제한`), 디스크 셰이더 워밍업(`SHDS`), 그리고 오픈 순수 C 외부 업스케일러(NVIDIA DLSS/DLAA/Frame Generation) 플러그인 ABI(`include/rsx_upscale_plugin.h`)를 제공합니다.

### 이전 업데이트 (2026-12-14 ~ 2026-12-16, 패치 0154~0163)

- **런처 홈 화면 SmoothMesh 선택기 및 #73/#81 균형 조정:** 런처 홈 화면 플레이 버튼 바로 아래에 **차량 곡면 (SmoothMesh)** 4단계 선택기(`최대 프레임` / `자동` / `쇼룸 최고 (기본)` / `항상 최고`)를 추가했고, 런처 설정 및 게임 안 `F2 → 설정 → 화면`과 양방향 동기화됩니다.
- **RSX·SPU 60 FPS 대규모 최적화 (패치 `0154`~`0163`):** sRGB 프레임버퍼 미러 캐시 재활성화, UMA 정점 슬랩 재사용 확대 및 GPU Vertex-Pull 고속화(불필요한 WC 업로드·반복 해시 제거), 드로우별 Write-Watch 잠금 제거, 기동 시 PSO 선행 준비 확대(`98,304`개)·읽기 전용 스텐실 비동기 처리·핫키 재시작 보존, GCM HALT 즉시 기상 및 적응형 SPU 대기 스핀 개선, 그리고 SmoothMesh SPU AVX2/FMA 비트 완전 일치 네이티브 가속을 **9종 훅**(`0x11590`, `0x11698`, `0x11298`, `0x11548`, `0x11C38`, `0x0BE38`, `0x14480`, `0x0C250`, `0x11B30`)으로 확대했습니다.
- **컨트롤러·레이싱 휠 및 편의성 수정 (#84, #86, #87, #89):** ESC 종료 확인창 보호(#86), GT6 메뉴·F2 오버레이 키보드 방향키 2칸 건너뜀 수정(#87), DualShock 3 DsHidMini SXS 압력 버튼 오프셋(`14 → 15`)·핫플러그·핸들 누수 수정(#84), Logitech G29 최초 클러치·보조 페달 입력 및 G27/G29 H-시프터 `0x91` 처리 개선(#89), 런타임 스레드·뮤텍스·디렉터리 지연 수정(`0159`)을 반영했습니다.

### 이전 디버깅 및 수정 내역 (2026-12-06 ~ 2026-12-07)

- **세이브 안정성 및 SPU 행 수정 (#56, #51):** SPU 락라인 스위퍼 TOCTOU 레이스, 비잠금 `MFC_GETLLAR` 128바이트 찢어짐, `SPU_RdEventStat`(`ch=0` / `pc=0x011A8`) 웨이크업 유실을 수정했습니다. `cellSaveData` 원자적 쓰기·직렬화, `cellFs` POSIX 플래그·FD 락·오버레이 쓰기 격리, `ppu_fs` 오프셋 쓰기 프리폴트/락을 적용했습니다.
- **HDD 100% 점유 및 SSD 쓰기 절감 (#55):** 회전식 HDD를 자동 감지(`StorageDeviceSeekPenaltyProperty`, `LD_PSO_LOW_IO=0|1`로 수동 제어 가능)하여 HDD에서는 `[shader-memory]`/`[shader-prepare]` 랜덤 I/O 경합을 차단하고 loose 프리웜 읽기를 1개 `IoPriorityVeryLow` 워커+페이싱(`LD_PSO_LOOSE_PACE_MS`)으로 제한했습니다. 또한 첫 실행에서 이중 읽기 없이 `pipelines_v1.pack`을 스트리밍 생성·부분 커밋해 Catch-22를 해소하고, `FindFirstFileExA`·2회차 팩 직접 부팅으로 수만 개 파일 스캔 프리징을 제거했으며 셰이더 캐시의 불필요한 `MOVEFILE_WRITE_THROUGH`를 제거했습니다(SSD 성능 회귀 0).
- **그림자 · 야간 스페큘러 · SSR5 야간 과밝음 · 차량 도색 · 태양 · HUD 잔상/노이즈 (#30, #46, #9, #33, #34, #50, #42, #41, #54, #44, #10):** `rsx_live_draw_is_gpu_depth`가 `D16` 섀도우(`zeta 1`) 및 1440p/4K 업스케일 `zeta 0`의 바이트 범위를 과대 계산해 `SubReflect` 동적 반사맵 6단계 밉맵과 `0:0x22C0000`/`0:0x2560000` 컬러·자동노출 블릿을 하이재킹하던 결함을 수정했고, 공유 아틀라스 `0:0x2560000`의 `RGBA8`/`FP16` 포맷 인식 픽업, `ld_color_surface_get` 1차 패스 bpp 일치, `4↔2`/`4↔1` 앨리어스 복원(`4↔8` 분리 유지), `surface_cube_window` 리맵 경로 연결, `B8` 알파 `FORCE_1` 및 `remap==0` 가드를 적용했습니다. 기존 `0126`/`0128` NaN-safe 수식·`SRV_BLACK_CUBE`·HUD `B8`·64 KB 공간 2D 일관성 수정을 모두 포함합니다.
- **전조등 L3 토글 · 17시 CPU 자동 점등 · 무조명 터널 (#34):** L3(키보드 `L`/`3`, R3 `4`) `자동 → 하향등 → 상향등 → 끔` 순환과 패싱 플래시(`GT6_HEADLIGHT_L3=0`), 16:55~17:00 CPU 시차 자동 점등, 황혼·터널 하향등+3D 빔 승격(`GT6_AUTO_DUSK_LIGHTS=0`)을 추가했습니다.
- **2인 분할화면 · 21:9/32:9 울트라와이드 · 60 FPS 일관성 (#21, #2, #18):** 분할화면 `1440x540` 서브렉트 공유·클립·뷰포트를 수정하고, F2 `21:9`/`32:9` 설정이 실제 울트라와이드 모니터에 좌우 여백 없이 맞도록(`LD_PRESENT_ASPECT`) 보정했으며 메뉴 `FrameInterval`(`0x005F0E3C`) 페이싱을 통일했습니다.
- **게임패드 조향 · 범용 네이티브 휠/FFB HLE · 오디오 (#57, #32, #49, #27, #39, #46, #52):** DS3 스쿼클 스틱 매핑(`PAD_STICK_SQUIRCLE`), SDL2/XInput 중앙·데드존·Y반전·PS3 헤더(`0x7C`) 버그를 수정했고, 런타임 옵트인 네이티브 USB 휠/FFB HLE 브리지(`GT6_NATIVE_WHEEL=1` / `GT6_NATIVE_G27=1`, 모터는 `GT6_NATIVE_WHEEL_TORQUE=EXPERIMENTAL` 추가 설정 시 동작, 미설정 시 오버헤드 0)를 Logitech RS50/G PRO(`046d:c272`/`c268`/`c276`)·G920·G27·DFGT·G25 및 비-로지텍 DirectInput 휠(Thrustmaster, Fanatec, Moza, Simagic, PXN, Cammus, Simucube, Asetek, `GT6Wheel.txt` 사용자 지정 휠 및 분리형 USB 페달/시프터)까지 확장했습니다. `SDL2.dll`의 `SDL_HAPTIC_INFINITY` 오버플로우·WGI Xbox 휠 FFB 차단·`DIERR_EFFECTPLAYING` 영구 락업·`cellPadLdd` 메뉴 버튼 유실(`len=0/0x74`) 및 포트 `<4` 라우팅·`vusb_g27` 바이트 10·포트 0 이중 입력·128버튼 `PAD_WHEEL_LOG=1`을 모두 수정했으며, SGX 오디오 헬퍼 3종(`spu_audio/audio_isa.{c,h}`, `audio_pm_kernel.c`)과 오디오 소프트리미터·NaN 격리·WASAPI 디클릭·SPU EQ NaN 누출 수정도 포함합니다.
- **CPU · RSX 성능 (#47, #17):** `a8dec1` SSE4.1+FMA 커널(`GT6_A8DEC1_SSE=1`), 4-way FP 메모, O(log N) 텍스처 LRU 힙, SRV/피드백 메모와 청정 PGO 프로필을 반영했습니다.

### 크레딧

- **[RPCS3](https://github.com/RPCS3/rpcs3)**: PlayStation 3 에뮬레이터입니다. 런처는 설치하는 동안 RPCS3 공식 빌드로 게임의 실행 파일과 펌웨어 모듈 하나를 복호화하고, 끝나면 지웁니다. 빌드는 RPCS3의 GT6 1.22용 커뮤니티 패치(AlexHaust, illusion 외)를 포트의 스위치로 만들며, PS3가 그란 투리스모 6를 어떻게 돌리는지에 대한 RPCS3의 작업이 이 포트의 기준이 되었습니다.
- **[ps3recomp](https://github.com/sp00nznet/ps3recomp)**(sp00nznet): 이 포트의 바탕인 정적 리컴파일러와 런타임입니다.
- **[Project Tourline 5](https://github.com/mathewdouglas/Project-Tourline-5)**(Gran Turismo 5 정적 리컴파일 PC 포트, MIT License): SSE4.1 SPU 정수 헬퍼(`spu_codegen_helpers.h`), TU 내 SPU 간접분기 디스패치 및 베이직블록 병합(`tools/spu_tour5_codegen.py`), 토폴로지 코어 배치, 소형 DMA·128B 스트라이프 락라인 기법, PC 마우스 메뉴 포인터 구조, 로컬 `SHDS` 셰이더 워밍업 및 동적 셰이더 방향, F2 실시간 디테일·렌더 전용 FPS 페이싱 제어, 오픈 순수 C 외부 업스케일러(NVIDIA DLSS/DLAA/Frame Generation) 플러그인 ABI(`include/rsx_upscale_plugin.h`) 설계에 영감을 주었으며 MIT 라이선스에 따라 GT6 전용으로 재구현했습니다. 감사합니다.
- **[MABEC](https://github.com/Mabec-games/Gran-Turismo-6-PC)**(Gran Turismo 6 PC, RPCS3용 GT6 빌드): PSN 없는 LAN 플레이 - 숨은 부팅 인자 "lanmode"와 abowen의 "LAN Room Sync Without PSN" 패치, RPCS3의 "Develop Settings" - 가 포트 LAN 모드의 바탕이고, Edo의 "Looser Chase Camera" 패치(포트의 느슨한 추적 카메라)와 게임 자체의 크레딧 설정 방법도 그 기록에서 알았습니다. 그 코드는 쓰지 않았고 사실만 썼습니다. 감사합니다.
- **[Dear ImGui](https://github.com/ocornut/imgui)**: 게임 안 메뉴입니다.
- **[Google Gemini](https://deepmind.google/technologies/gemini/) (Antigravity)**: 리버스 엔지니어링 분석, RSX/D3D12/SPU/FFB 디버깅 및 패치 엔지니어링에 기여했습니다.

### 저사양 PC

이 포트는 그래픽카드가 아니라 CPU(게임 자체 스레드, SPU 작업, 그리기 요청)에서 막힙니다. 그래서 약한 GPU나 낮은 해상도는 기대만큼 도움이 되지 않습니다. 프레임 수치는 약속하지 않으며, 측정한 숫자도 여기에 없습니다.

- **런처 설정의 "저사양 PC 모드"**(기본 꺼짐): 안티에일리어싱을 끄고(`GT6_AA=off`) 소리 버퍼를 40에서 80 ms로 늘립니다(`PS3_AUDIO_BUF_MS=80`). 게임을 시작할 때 적용됩니다. 대가: 가장자리에 계단이 보이고 소리가 약 40 ms 늦습니다.
- **해상도 720p**가 가장 가볍습니다. "휴대용(UMPC) 권장 설정" 버튼은 720p, 안티에일리어싱 끄기, 전체 화면 시작을 한 번에 켭니다.
- 다른 프로그램을 닫고, Windows 전원 계획을 "고성능"으로 하고, 노트북은 전원을 연결하세요.
- 실험용 스위치(명령 프롬프트에서 변수를 먼저 설정한 뒤 `PLAY_GT6.bat` 실행): `PS3_USLEEP_BACKOFF_US=1000`(CPU 사용과 발열을 줄이지만 여유 없는 프레임에서 fps가 조금 내려갈 수 있음), `LD_PSO_PREWARM_THREADS=2`(백그라운드 파이프라인 빌드 스레드를 줄임, 기본 6; 새 트랙 첫 방문에서 끊김이 길어질 수 있음).

### 빌드(개요)와 라이선스

빌드 방법은 [BUILD.md](BUILD.md)(영어)에 있고, 라이선스는 위의 영어 부분(License)과 같습니다. 포트 자체의 코드는 [MIT 라이선스](LICENSE)이고, 게임과 게임에서 나온 것(릴리스 exe 안의 리컴파일된 게임 코드 포함)은 라이선스 대상이 아니며 Sony Interactive Entertainment와 Polyphony Digital의 것입니다.
