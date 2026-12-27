# How the Windows port works

[Documentation](README.md) · [Build guide](BUILD.md)

## From a Vulkan call to Adreno 690

The Windows Vulkan loader reads the selected ICD manifest and loads the Turnip DLL. Turnip uses its [GSL backend](../mesa/src/freedreno/vulkan/tu_knl_gsl.cc) to communicate with Qualcomm’s installed graphics stack through `libgsluser.dll`. The [Win32 WSI code](../mesa/src/vulkan/wsi/wsi_common_win32.cpp) handles presentation to Windows surfaces. Zink is a separate OpenGL implementation that uses Vulkan.

The patch enables `-Dfreedreno-kmds=gsl` in [Mesa options](../mesa/meson.options) and includes the backend in the [Turnip build](../mesa/src/freedreno/vulkan/meson.build). The repository ships the modified files and a unified patch, each targeting the same upstream release.

## Why one DLL needs two working entry tables

ARM64X combines a native ARM64 view and an ARM64EC view usable by x64 applications. The older DLL exported the ICD discovery functions in both views. An x64 client could still receive a null pointer when requesting `vkCreateInstance` through `vk_icdGetInstanceProcAddr`.

The generated entry tables use weak symbols for optional functions. With the observed ARM64EC toolchain, the table could resolve an implemented function to a null fallback. Changing link order alone did not restore instance creation.

[The link helper](../scripts/gen_arm64x.py) reads defined symbols with LLVM, recompiles the Turnip, WSI, common Vulkan and command enqueue tables, then links both views. Implemented entries use strong references. Missing optional entries remain null. The helper works on build outputs and copies of archives, leaving the upstream source tree intact during relinking.

When updating Mesa or LLVM, review the generated table format, decorated names and GPU generation template values. Validate instance creation and actual GPU work from all three client architectures. The [recorded results](EVIDENCE_INDEX.md) give a baseline.

## December 27, 2026 backends

[GSL Stable](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261227) · [WDDM Preview](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261227)

- Backports 17 fixes from Mesa 26.3.2, 26.3.3 and main, including Akisaira’s `e3a40700`.
- Adreno 690 enables LRZ fast clear, direction tracking and feedback by default. Turnip allocates LRZ fast-clear metadata for feedback and guards fast clear in secondary command buffers. `FD_LRZ_FLUSH` followed by WFI orders subsequent work.
- Win32 presentation propagates fence wait failures, skips failed frames and synchronizes swapchain status.
- WDDM Preview retains Bridge Cut #1 and swap-pop BO retirement, with KMT destruction outside the retirement lock. A single paging wait covers `MapGpuVirtualAddress` and `MakeResident`, improving BO allocation by 21–26% in the measured workload. Set `TU_WDDM_PROFILE=1` for paging metrics.
- WDDM enables Win32 external memory, semaphores and fences by default. `TU_WSI_NATIVE_PM=1` opts into the experimental native UBWC presentation path through `IPresentationManager`.

Set `TU_A690_LRZ_FAST_CLEAR=0`, `TU_A690_LRZ_DIR_TRACKING=0` or `TU_A690_LRZ_FEEDBACK=0` to disable the corresponding feature. `TU_A690_LRZ_SYNC_MODE` defaults to `flush_wfi` and also accepts `rb_done` and `off`. The A690 pre-CCU and post-compute waits default to enabled and accept `TU_A690_CCU_WFI=0` and `TU_A690_COMPUTE_WFI=0`. Scoped draw synchronization is opt-in via `TU_A690_DRAW_SYNC=1`.

On WDDM, use `TU_WDDM_EXTERNAL_MEMORY=0`, `TU_WDDM_EXTERNAL_MEMORY_HOST=0`, `TU_WDDM_EXTERNAL_SEMAPHORE=0` or `TU_WDDM_EXTERNAL_FENCE=0` to disable the corresponding interop extension. The experimental presentation path resolves optional DLL entry points at runtime.

- 3DMark Steel Nomad Light Vulkan · **1,039–1,041** at **7.70–7.72 FPS**, about **88%** of native **1,187**.
- MuMu LuDaShi · **2,173,588 total / 1,587,978 GPU**.
- MuMu AnTuTu · **1,330,974 total / 261,654 GPU / 246,644 UX**.

## Adapted changes

The project credits [strongtz/mesa](https://github.com/strongtz/mesa), [happyme531/mesa-turnip-windows](https://github.com/happyme531/mesa-turnip-windows), and **Akisaira** ([gaokun3-dev/mesa](https://github.com/gaokun3-dev/mesa)) for changes incorporated into this port. The original project notes recorded these abbreviated revision IDs.

| Revision | Source | Area |
| --- | --- | --- |
| `977157a41a4` | `strongtz/mesa` / `happyme531` | Cache maintenance for host-coherent memory |
| `c78e9baf503` | `strongtz/mesa` / `happyme531` | Missing graphics pipeline library variants |
| `02983d680ef` | `strongtz/mesa` / `happyme531` | Multisampled rendering with cube-compatible images |
| `b36897f` | `strongtz/mesa` / `happyme531` | Cleanup on dynamic command insertion failure |
| `85358ed54db` | `strongtz/mesa` / `happyme531` | IR3 shader disk caching on Windows |
| `c00f23de340` | `strongtz/mesa` / `happyme531` | Batching aligned buffer copies |
| `aee36f88326` | `strongtz/mesa` / `happyme531` | Presentation timing mutex initialization |
| `eca2f80c` | `gaokun3-dev/mesa` (Akisaira) | Initialize `dynamic_offset_loc` to `UINT32_MAX` and clamp/pad constant loads on A690 |
| `40266521` | `gaokun3-dev/mesa` (Akisaira) | Write typed zero for undefined `ir3` phi sources |

## Experimental WDDM backend

The [SC8280XP backend](../mesa/src/freedreno/vulkan/tu_knl_wddm.cc) and
[standalone probe](../scripts/wddm_probe.cpp) adapt the context, allocation,
synchronization and submission code from
[strongtz/mesa at 16f87fb](https://github.com/strongtz/mesa/blob/16f87fbcc8e1aced8b2778e4df639762974f9e34/src/freedreno/vulkan/tu_knl_wddm.cc).
The backend uses D3DKMT directly and retains this project's Win32 presentation path.

The initial target is Adreno 690 with Qualcomm driver 30.0.4375.5500.
The adapter check requires QCT 4.49, private identifier `0x5002b2` and
4 MiB GMEM. Mesa uses chip ID `0x06090000`. The X Elite address-width
field at byte 960 reads zero here. The probe reported 48 bits per process
through D3D12. The backend restricts allocations to a 64 GiB window starting
at 4 GiB. Other driver versions need independent validation.

Build the probe from an ARM64 Visual Studio developer prompt.

```bat
cl /EHsc /std:c++17 scripts\wddm_probe.cpp /link gdi32.lib dxgi.lib d3d12.lib
wddm_probe.exe
wddm_probe.exe --memory
wddm_probe.exe --submit
```

The default mode queries the adapter. The memory test creates a context
and verifies CPU readback of a 64 KiB allocation. The submission test also
checks a GPU-written marker and a monitored fence. Only run the latter
two on a test system with the matching driver. Save open work first.

Local ARM64, ARM64EC and x64 tests loaded the same experimental ARM64X ICD,
checked 256 compute results and read back a 256 by 256 triangle. The initial hidden-window check exercised presentation calls. See the [validation record](EVIDENCE_INDEX.md) for subsequent visible-window and interop results.
