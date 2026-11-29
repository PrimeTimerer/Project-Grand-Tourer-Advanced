# Optional native G27 USB / force-feedback bridge for GT6

This is an optional, standalone SDL2 proxy for the Windows build of
Project Grand Tourer Advanced. It presents a virtual Logitech G27
(`046d:c29b`) to Gran Turismo 6's USB driver while reading input from a
physical Logitech G29 (`046d:c24f`). The game can then send its own USB
force-feedback reports to the wheel; the bridge does not synthesize forces.

The included `dist/SDL2.dll` is the **Windows x64 v0.7.8 native HLE build**,
with the pedal mapping used in the tested package. It supports steering,
throttle, brake, clutch, H-pattern shifter, paddles, button input, virtual
`cellUsbd` services, `cellPadLdd` support and opt-in SDL2 haptics. A tester
using a G29 on Windows has reported those functions working in game.
Compatibility with other devices and different executable layouts has not
been verified.

This module does not change the port's existing controller/"wheel as pad"
implementation, numbered patches or main executable.

## Installing the prebuilt DLL (Windows)

1. Close the game and back up its existing `SDL2.dll` and `GT6Wheel.txt`
   (if present). Rename the **existing** `SDL2.dll` to `SDL2_orig.dll` in the
   same folder as `GT6Recomp.exe`.
2. Copy `dist/SDL2.dll` into that folder. Do not rename the new proxy DLL.
3. To enable force feedback, copy `dist/GT6-G27-FFB-ENABLE.txt` beside
   `GT6Recomp.exe`. It currently contains `30` (30% gain). Set a value from
   `0` to `100` for a different gain; negative values reverse polarity.
   Without the marker, force-feedback motor output is disabled.
4. Set the Logitech wheel to **900 degrees** in G HUB. To prevent duplicate
   input from the port's existing controller mapper, optionally use
   `dist/GT6-G29-NATIVE-ONLY.txt` as `GT6Wheel.txt` after backing up the
   existing file. If you have other devices configured, merge only the
   `[046d:c24f]` section rather than replacing their configuration.
5. Start the game and test at low FFB gain first. If resistance or feedback
   behaves unexpectedly, stop the game and disconnect the wheel's power.

The bridge can write diagnostic files (`GT6-G27-BOOT.txt`,
`GT6-G27-SDL-INIT.txt`, `GT6-G27-NATIVE-TEST.txt`) beside the executable or
in `%TEMP%`. To uninstall, close the game, remove the proxy `SDL2.dll` and
restore your backed-up original library and configuration.

## Building from source

On Linux, install GCC, Python 3 and GNU binutils with an `ld` supporting
`-m i386pep` (`objcopy`, `objdump` also required). Supply **your own copy**
of the original game's `SDL2.dll` so the proxy can reproduce its export
table. The original library is not needed to run `make test`.

```sh
bash dll/build_native.sh /path/to/original/SDL2.dll --hle
```

The output is `dll/build/native-hle/SDL2-proxy-native-hle.dll` (rename it to
`SDL2.dll` when installing). The build verifies the SDL2 export forwarding:
845 total exports with 844 forwarded to `SDL2_orig.dll` and one wrapped
entry point. A compatible original SDL2 DLL must remain beside the proxy
when running the game.

Offline regression tests:

```sh
make test
```

## Implementation

- `vusb_g27.*`, `wheel_bus.*`: G27 descriptor, HID and USB report model.
- `lv2_usb_*`, `hle_usb_bridge.*`: native USB calls, transfers and callbacks.
- `pad_ldd.*`, `integration/gt6_hle_registration.*`: logical pad services.
- `g29_input.*`, `ffb_core.*`, `ffb_pump.*`: host input and force processing.
- `dll/sdl2_proxy_native.c`: SDL input and passthrough, HLE initialization,
  FFB opt-in and proxy lifecycle.
- `dll/build_native.sh`: deterministic PE build and export checks.
- `tests/`, `dll/tests/`: portable test harnesses.

License: MIT (see `LICENSE`).
