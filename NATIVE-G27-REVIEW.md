# Native G29 → virtual G27: engine-only review

Base: Project Grand Tourer Advanced ff3d77241, ps3recomp 4e8f3ca87.
The only new runtime patch is 0091-native-g27-integrated-hle-and-polling.patch.
It is the same functional wheel patch called 0109 in the integrated RSX R4
branch. The renderer patches from that branch are deliberately excluded.

## Maintainer's review points

1. **Prebuilt SDL2.dll:** None is committed. A Windows build uses the official
   SDL2 package specified by the port's own CMake configuration.
2. **Missing sdl2_proxy_probe.c:** There is no proxy and no include of this
   file. The old PR #40 is not modified by this branch.
3. **Executable signatures:** The wheel is compiled into the port's runtime.
   No instruction-pattern scanning or version-specific address lookup is
   required.
4. **Concurrent SDL input:** The background input worker calls the existing
   port's cellPad SDL backend. It uses the same pad lock as guest cellPad and
   does not hold a second independent SDL joystick handle. Sampling is
   limited to one update every 8 ms; the worker checks every 4 ms and skips
   on lock contention.
5. **Generated public repository:** This branch carries a numbered patch
   against the pinned ps3recomp runtime, sources, CMake wiring and tests.
   Applying it to the maintainer's source-development tree still requires
   review and their integration.

## Source audit: known limitations

- The separate host worker still exists, although SDL input ownership and
  locking are unified. Calling it "single-threaded input" would be false.
- The native wheel poll runs while cellPad's shared spin/yield lock is held.
  When motor torque is enabled, this path can call
  gt6_usb_sync_ffb_tick (which holds the USB mutex) and then
  SDL_HapticUpdateEffect/RunEffect. It is not proven that these operations
  stay below a frame budget on the real G29/G HUB driver. A speculative
  lock-splitting rewrite would need a separate motor-handle lifetime design
  and real measurements, so it is intentionally deferred.
- HLE registration/callback dispatch is source-driven; the native branch
  now also enables the optional GT6_USB_HLE_TRACE hook on the executable
  target. Previously the compile define existed on ps3recomp_runtime only,
  while ppu_hle.cpp was compiled into GT6Recomp.
- No complete Windows GT6Recomp.exe has been built in the source-only CI.
  Hardware G29 input/FFB tests exist only for the older proxy 0.7.8, whose
  stuttering and audio crackling remain unresolved on this new architecture.
- All motor output remains opt-in via
  GT6_NATIVE_G27_TORQUE=EXPERIMENTAL. A hardware test must verify STOP on
  disconnect, exit and failure, as well as a conservative 10% first gain.

## Reproducible checks

- Standard port patches 0001–0090 plus this 0091 on the pinned runtime:
  patch application PASS, with no RSX R4 patches required.
- 16 G29/USB/HLE/FFB core tests: PASS, including mock SDL/PPU paths.
- USB changed/unchanged cadence model: check in CI.
- Actual patched sys_memory allocator, including guest range accounting
  and avoiding an overlapping game allocation: PASS.
- Compile-only real integration/gt6_native_runtime.c and HLE registration
  against pinned ps3recomp runtime headers on Linux: PASS. This does not
  check the Windows-only branch or build the generated executable.
- Compile-only real patched cellPad.c and SDL FFB backend with unmodified
  upstream SDL2 release-2.32.10 headers: PASS (Linux SDL backend). CI pins
  the exact source SHA. This does not substitute for Windows hardware tests.
- Windows full build, SDL/USB lock latency, physical FFB, p95/p99 frametime
  and audio crackling: **NOT TESTED**. See BUILD-NATIVE-G27-PL.md.

The branch is a reviewable source candidate, not a shipping or
hardware-qualified release.
