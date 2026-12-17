# GT6 External Upscaler / DLSS / Frame Generation Plugin ABI (v1)

Inspired by **Project Tourline 5** (`mathewdouglas/Project-Tourline-5`, MIT License).

GT6Recomp keeps its repository 100% open-source and free of proprietary SDK headers or binaries.
To add NVIDIA DLSS Super Resolution, DLAA, or DLSS Frame Generation (via NVIDIA Streamline SDK),
build a DLL exporting `rsx_upscale_plugin_query_v1` matching [rsx_upscale_plugin.h](../../include/rsx_upscale_plugin.h)
and place `gt6_upscale_dlss.dll` next to `GT6Recomp.exe` (or inside `plugins/gt6_upscale_dlss.dll`).

## Quick Reference Build (Stub Smoke Test)

```powershell
clang-cl /LD /O2 /W4 /WX gt6_upscale_dlss_stub.c /Fe:gt6_upscale_dlss.dll
```

## Runtime Switches

- **F2 -> Settings -> Display**: Select DLSS/DLAA mode and Frame Generation live.
- **`GT6_UPSCALE_DLL=<path>`**: Load an explicit plugin DLL path.
- **`GT6_UPSCALE_PLUGIN=0`**: Disable external upscaler plugin loading completely (instant rollback).
