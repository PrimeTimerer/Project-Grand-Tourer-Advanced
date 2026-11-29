#!/usr/bin/env bash
set -euo pipefail

# Experimental GT6 native-G27 DLL for the compatible PC recomp HLE layouts.
# Linux GCC/PE linker; no game's proprietary files are redistributed.
if [[ $# -lt 1 || $# -gt 2 || ( $# -eq 2 && "$2" != "--hle" ) ]]; then
  echo 'usage: ./build_native.sh ORIGINAL_SDL2_DLL [--hle]' >&2
  exit 2
fi
original_sdl="$1"
hle_mode=0
if [[ ${2:-} == --hle ]]; then hle_mode=1; fi
script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project_dir="$(cd -- "$script_dir/.." && pwd)"
if (( hle_mode )); then
  output_dir="$script_dir/build/native-hle"
  dll_file='SDL2-proxy-native-hle.dll'
else
  output_dir="$script_dir/build/native"
  dll_file='SDL2-proxy-native.dll'
fi
mkdir -p "$output_dir"

python3 "$script_dir/generate_sdl_proxy_def.py" "$original_sdl" "$output_dir/SDL2_proxy.def"
flags=(-O2 -Wall -Wextra -Werror -std=c11 -mabi=ms -mno-red-zone -fPIC -fno-stack-protector -fstack-clash-protection
       -fno-asynchronous-unwind-tables -fno-unwind-tables -ffreestanding -fno-builtin)
if (( hle_mode )); then
  flags+=(-DGT6_NATIVE_HLE_DLL=1 -DGT6_NATIVE_G27_HLE_ABI_COMPLETE=1)
fi
gcc "${flags[@]}" -c "$script_dir/winimports_stubs.c" -o "$output_dir/winimports.o"
objcopy -R .comment -R .note.GNU-stack "$output_dir/winimports.o" "$output_dir/winimports.clean.o"
ld -m i386pep -shared --no-insert-timestamp --entry 0 \
  --out-implib "$output_dir/libgt6_kernel32.a" \
  -o "$output_dir/kernel32-import-maker.dll" \
  "$output_dir/winimports.clean.o" "$script_dir/winimports.def"

sources=(ffb_core.c ffb_pump.c g29_input.c vusb_g27.c wheel_bus.c
         lv2_usb_bridge.c lv2_usb_abi.c hle_usb_bridge.c lv2_usb_sync.c
         dll/win_crt.c dll/sdl2_proxy_native.c)
if (( hle_mode )); then sources+=(integration/gt6_hle_registration.c pad_ldd.c); fi
objects=()
for source in "${sources[@]}"; do
  obj="$output_dir/$(basename "$source" .c).o"
  gcc "${flags[@]}" -D_WIN32 -I "$script_dir/wincompat" -I "$script_dir" -I "$project_dir" \
      -c "$project_dir/$source" -o "$obj"
  obj_clean="${obj%.o}.clean.o"
  objcopy -R .comment -R .note.GNU-stack "$obj" "$obj_clean"
  objects+=("$obj_clean")
done

ld -m i386pep -shared --no-insert-timestamp --entry DllMain \
   --dynamicbase --nxcompat -o "$output_dir/$dll_file" \
   "${objects[@]}" "$output_dir/SDL2_proxy.def" \
   "$output_dir/libgt6_kernel32.a"
python3 "$script_dir/verify_proxy.py" "$original_sdl" "$output_dir/$dll_file"
sha256sum "$output_dir/$dll_file"
