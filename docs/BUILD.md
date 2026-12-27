# Build Turnip for Windows on ARM

This procedure builds the Vulkan driver. The release packager reuses existing Zink binaries.

Use an unmodified Mesa 26.3.1 release tarball. The files in `mesa/` are an overlay. Either copy that tree over the extracted sources **or**
apply the complete LF patch below. It includes the GSL Meson options.

Run these commands in one PowerShell session from the repository root. Adjust paths to your installation.
Use an empty build root when changing sources or compilers.

```powershell
$src = 'D:\src\mesa-26.3.1'
$patch = (Resolve-Path .\patches\mesa-26.3.1-8280xp-woa.patch).Path
git -C $src apply --check $patch
if ($LASTEXITCODE) { throw 'Patch check failed' }
git -C $src apply $patch
if ($LASTEXITCODE) { throw 'Patch failed' }
```

## Toolchain and dependencies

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

The December 16 build used prepopulated dependencies. For offline builds, populate `subprojects/` with DirectX-Headers-1.0
(v1.619.1), libarchive-3.7.2, libxml2-2.11.6 and zlib-1.3.1 including their
Meson build files. For a plain zlib 1.3.1 extraction without Meson files,
copy `build-config/zlib-1.3.1.meson.build` into that directory as `meson.build`.

```powershell
.\scripts\build-arm64x.ps1 -MesaSrc $src -BuildRoot D:\build\turnip-2631 `
  -VsDevCmd 'D:\VS2022BuildTools\VC\Auxiliary\Build\vcvarsall.bat' `
  -LlvmBin D:\LLVM\bin -PythonExe $py `
  -ToolsPath 'D:\tools\glslang\bin;D:\tools\winflexbison'
```

## Experimental direct WDDM build

The command above defaults to GSL. For a separate experimental build, use
the same arguments with `-Backend wddm` and a different `-BuildRoot`.
Both builds output the same filenames. Keep the WDDM manifest and DLL in
their own directory. Select that manifest for one test process only.
See [WDDM bring-up](https://github.com/KarenKastlana/mesa-8280xp-woa/blob/wddm/docs/PORTING.md#experimental-wddm-backend) for hardware limits.

WDDM enables `VK_KHR_external_semaphore_win32` and
`VK_KHR_external_fence_win32` by default. Set `TU_WDDM_EXTERNAL_SEMAPHORE=0`
or `TU_WDDM_EXTERNAL_FENCE=0` to disable the corresponding extension.
The semaphore path supports unnamed `OPAQUE_WIN32` handles for timeline semaphores.
`scripts/wddm_external_semaphore_test.cpp` exercises export, import, queue
signaling, timeouts, and re-export between two devices on the same adapter.

WDDM enables `VK_KHR_external_memory_win32` by default. Set
`TU_WDDM_EXTERNAL_MEMORY=0` to disable it. Unnamed `OPAQUE_WIN32` NT
handles support buffer and dedicated 2D image export and import between
Turnip devices on this adapter. Images support linear or optimal tiling,
RGBA8 or BGRA8 UNORM/sRGB, one sample, one layer and one mip. Use identical
resource parameters, allocation size and memory type index on both devices.
The exporter supplies the size and index because Vulkan excludes opaque
handles from `vkGetMemoryWin32HandlePropertiesKHR` (VUID 00666). Close the
application handle after import. Re-export of imported memory is unsupported.

`VK_EXT_external_memory_host` supports importing committed, read/write
`HOST_ALLOCATION_EXT` pages for buffers. Use a 4096-byte aligned address
and a size divisible by 4096. Intersect the buffer requirements with
`vkGetMemoryHostPointerPropertiesEXT` to select cached coherent memory.
Keep the pages allocated through `vkFreeMemory`. Set
`TU_WDDM_EXTERNAL_MEMORY_HOST=0` to disable this extension independently.
Run `wddm_probe --host-standard --existing` for the direct KMT check and
`scripts/wddm_interop_test.cpp` for Vulkan host and two-device sharing tests.
The test accepts `--no-host` or `--no-win32` to verify the corresponding opt-out.

Turnip also accepts unnamed
`D3D12_RESOURCE` handles for dedicated transfer buffers and dedicated
2D images on the same adapter. Import with `VkImportMemoryWin32HandleInfoKHR`
and `VkMemoryDedicatedAllocateInfo`, using a memory type returned by
`vkGetMemoryWin32HandlePropertiesKHR`.

On SC8280XP with QCT 4.49, direct image imports require a committed
`ROW_MAJOR` texture on a shared cross-adapter heap. The matching Vulkan
image uses linear tiling, one mip level, one array layer, one sample, and
RGBA8 or BGRA8 in UNORM or sRGB. Texels start at allocation offset zero
and the row pitch is `align(width * 4, 128)`. The D3D12 copy-buffer
footprint has its own 256-byte row alignment.

Run `scripts/wddm_external_memory_test.cpp` with `--direct-texture` for
1920×1080 or `--direct-texture --padded` for 130×89. Both modes verify every
pixel in both directions through the shared image with a fence wait at
each API handoff. They also check that `UNKNOWN` layout, mismatched extents
or formats, and optimal Vulkan tiling are rejected.

Run `--texture` or `--texture --padded` to exercise the existing path
through a shared linear buffer and a Vulkan optimal-tiling image. The
default mode exercises dedicated buffer sharing.

Run the test with `--cross-process` and enable both experimental switches to
check shared storage and a timeline GPU wait across two processes. An
optional child executable path lets the producer and consumer use different
architectures. The test passes only the buffer, semaphore, and ready-event
handles to the child. The child queues its wait before the producer signals.

## Verify the output

For the example paths above, run the following in a dedicated PowerShell window. These variables affect that window and its child processes only.

```powershell
$env:VK_DRIVER_FILES = "D:\build\turnip-2631\turnip-arm64x\turnip_icd.json"
$env:VK_ICD_FILENAMES = $env:VK_DRIVER_FILES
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

After validating ARM64, ARM64EC and x64 clients, download the original
[20261215 ZIP](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261215).
The packager checks its SHA-256, reuses its installer and Zink files, and
replaces the Turnip DLL, ICD JSON, toolbox and launchers. Supply a new
destination filename. This step does not install or publish anything.

```powershell
& $py .\scripts\package_release.py .\mesa-turnip-26.3.1-8280xp-arm64x-20261215.zip D:\build\turnip-2631\turnip-arm64x .\turnip-updated.zip
```
