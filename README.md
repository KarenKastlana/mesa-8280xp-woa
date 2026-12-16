# mesa-8280xp-woa

Mesa `26.3.1` (**Turnip Vulkan 1.3.363 + Zink OpenGL 4.6**) Windows on ARM port and patchset for **Qualcomm Snapdragon 8cx Gen 3 (SC8280XP / Adreno 690)** on **Windows 11 ARM64**, bridging userspace Vulkan/OpenGL through Qualcomm's `libgsluser.dll` to `qcdxkm8280.sys` — with **ARM64X single hybrid DLL** support (serving ARM64, ARM64EC and x64 apps) and **no kernel driver modification / HVCI stays enabled**.

> **Status**: Public release — see [Releases](https://github.com/KarenKastlana/mesa-8280xp-woa/releases) for prebuilt ARM64X Turnip + Zink binaries and one-click installer.

## Authors & Credits

- **KarenKastlana**
- **Gemini** (Co-author)
- **GPT** (OpenAI Codex) — ARM64EC entrypoint repair, build automation and Vulkan validation
- Based on upstream [Mesa 26.3.1](https://www.mesa3d.org/) (MIT License)
- Includes 7 cherry-picked/adapted patches from `strongtz/mesa` and `happyme531/mesa-turnip-windows` (see [docs/PROJECT_STATUS.md](docs/PROJECT_STATUS.md))

## Key Highlights (2026-12-15)

- **Original Windows GSL Backend (`tu_knl_gsl.cc`)**: Bridges Turnip directly to Qualcomm's `libgsluser.dll` on SC8280XP (Adreno 690, `chip_id = 0x06090000`).
- **ARM64X Single Hybrid DLL**: Built with VS 2022 Build Tools + `clang-cl` + `lld-link /machine:arm64x`, producing a single `vulkan_freedreno.dll` serving ARM64, ARM64EC and x64 applications.
- **Windows Exit Crash Fix (`0xC0000005`)**: Fixed upstream `util_barrier_wait` / `util_queue_finish` race conditions on Windows (`u_thread.c`, `u_queue.c`).
- **Adreno 690 Rendering & Performance Defaults**: Zero-env-var `sysmem` default (eliminating heavy-load GMEM artifacts), 8 native Adreno 690 `magic_raw` register overrides, `TU_DS_UBWC`, `TU_FIBERS_4X`, `TU_VSC_LARGE`, `TU_FORCE_THREAD128`, `TU_CCU_CONCURRENT=2`, and Windows IR3 disk cache enabled.
- **Game/Emulator Compatibility**: Safe defaults verified with Eden ARM64 (*Super Mario Odyssey* — clean launch, accurate colors, 60 FPS), with optional Turbo env flags (`TU_EARLY_PREAMBLE_PS=1`, `TU_MUTABLE_UBWC=1`) for benchmarking.

## Benchmarks (HUAWEI MateBook E Go / SC8280XP / Adreno 690)

### 3DMark Steel Nomad Light Vulkan · 2026-12-16

**1,082 points · 8.02 FPS** on the locally installed ARM64X fix.
The 3DMark Demo x64 UI launched the native ARM64 workload with only the
Turnip ICD configured. The renderer loaded `vulkan_freedreno.dll` and
completed the run without adding Microsoft's DZN ICD.

This run confirms the single-ICD launch path. It used the local suite build,
which differs from the GitHub release binary. The earlier 1,096-point run
used the DZN workaround and is included below for context.

### Earlier results

| Workload | Turnip `26.3.1` (ARM64X) | Qualcomm Native | Notes |
| :--- | :--- | :--- | :--- |
| **3DMark Steel Nomad Light** (3DMark UI, DZN workaround, `2026-12-15`) | **`1,096` pts (`8.12 FPS`)** | `1,108` pts (DX12) / `1,219` pts (VK) | **+26.5%** vs old Turnip (`866` pts), zero artifacts |
| **3DMark Steel Nomad Light** (2560×1440 Windowed, Safe Default) | `7.68–7.83 FPS` | `8.36 FPS` (~1,128 pts) | Zero artifacts, `EXIT:0` |
| **3DMark Steel Nomad Light** (2560×1440 Windowed, Turbo) | **`8.23–8.25 FPS` (~1,112–1,114 pts)** | `8.36 FPS` (~1,128 pts) | **~98.5%–98.7%** of native |
| **3DMark Steel Nomad Light** (2560×1600 Fullscreen) | `~8.24 FPS` | `9.21 FPS` (~1,243 pts) | Gap due to D3D11/DXGI vs D3D12 zero-copy WSI |
| **OpenGL 4.6 (Zink)** — GLview 7.4 (64-bit, 3.0–4.5) | `212–256 FPS` PASS | — | Runs via `vulkan-1.dll` |
| **Eden ARM64** (*Super Mario Odyssey*) | **60 FPS** | — | Zero env vars, no artifacts/crashes |
| **`vk_bench.exe` / `wsi_bench.exe`** | `838.2 GFLOPS` / `1148.2 FPS` | — | `EXIT:0` |

## Using the single ICD

The 2026-12-15 build could enumerate Turnip in native ARM64 apps but fail
to resolve `vkCreateInstance` in x64 apps. The 20261216 release passed compute and rendering workloads on SC8280XP
using ARM64, ARM64EC and x64 applications with the same Turnip ICD.

For a process-only launch, run `turnip\vulkan\run-with-turnip.cmd app.exe`
from the extracted package. For the installed driver, use toolbox option 1.
Both `VK_DRIVER_FILES` and `VK_ICD_FILENAMES` should point to just
`C:\Program Files\Turnip\vulkan\turnip_icd.json`. For 3DMark, fully exit Steam and
3DMark, then restart Steam after changing the environment. The older 3DMark workaround added DZN,
which could select a Microsoft Direct3D12 device instead of Turnip.

## Build Turnip for Windows on ARM

Use an unmodified Mesa 26.3.1 release tarball. The 57 files in `mesa/`
are an overlay. Either copy that tree over the extracted sources **or**
apply the complete LF patch below. It includes the GSL Meson options.

Run in PowerShell from this repository. Adjust paths to your installation.
Use an empty build root when changing sources or compilers.

```powershell
$src = 'D:\src\mesa-26.3.1'
$patch = (Resolve-Path .\patches\mesa-26.3.1-8280xp-woa.patch).Path
git -C $src apply --check $patch
if ($LASTEXITCODE) { throw 'Patch check failed' }
git -C $src apply $patch
if ($LASTEXITCODE) { throw 'Patch failed' }
```

Use VS 2022 Build Tools with ARM64 and ARM64EC libraries, Windows SDK
10.0.26100.0, LLVM 23.1.7 (including clang-cl, lld-link, llvm-lib, llvm-ar
and llvm-nm), Python 3.11, glslangValidator, win_flex and win_bison.
The build script uses Meson offline mode. Prepare dependencies first.

```powershell
python -m venv .venv
$py = (Resolve-Path .\.venv\Scripts\python.exe).Path
& $py -m pip install meson==1.12.1 ninja==1.13.2 mako packaging PyYAML
& $py -m mesonbuild.mesonmain subprojects download --sourcedir $src DirectX-Headers libarchive libxml2 zlib
```

For offline builds, prepopulate `subprojects/` with DirectX-Headers-1.0
(v1.619.1), libarchive-3.7.2, libxml2-2.11.6 and zlib-1.3.1 including their
Meson build files. For a plain zlib 1.3.1 extraction without Meson files,
copy `build-config/zlib-1.3.1.meson.build` into that directory as `meson.build`.

```powershell
.\scripts\build-arm64x.ps1 -MesaSrc $src -BuildRoot D:\build\turnip-2631 `
  -VsDevCmd 'D:\VS2022BuildTools\VC\Auxiliary\Build\vcvarsall.bat' `
  -LlvmBin D:\LLVM\bin -PythonExe $py `
  -ToolsPath 'D:\tools\glslang\bin;D:\tools\winflexbison'
```

Use `turnip-arm64x/vulkan_freedreno.dll` and `turnip-arm64x/turnip_icd.json`
together. Intermediate architecture builds are linker inputs only.
The build recompiles four generated ARM64EC tables against defined symbols
before linking both views. This step depends on Mesa 26.3.1 table layouts
and LLVM ARM64EC name decoration. Recheck these when upgrading.

To validate, point both Vulkan variables in a fresh shell at that single
manifest. Run ARM64, ARM64EC and x64 Vulkan clients separately. All three should
enumerate Turnip Adreno 690 with Vulkan 1.3.363 and complete GPU work.
Checking PE exports alone cannot establish that the ICD works.

## Package a release

After validating both architectures, download the original
[20261215 ZIP](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261215).
The packager checks its SHA-256, reuses its installer and Zink files, and
replaces the Turnip DLL, ICD JSON, toolbox and launchers. Supply a new
destination filename. This step does not install or publish anything.

```powershell
& $py .\scripts\package_release.py .\mesa-turnip-26.3.1-8280xp-arm64x-20261215.zip D:\build\turnip-2631\turnip-arm64x .\turnip-updated.zip
```

## License

This repository contains patches and build configurations for [Mesa](https://www.mesa3d.org/), licensed under the MIT License (and other compatible open-source licenses as documented in upstream Mesa's `docs/license.rst`).
