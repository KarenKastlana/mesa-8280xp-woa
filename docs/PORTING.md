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

## Adreno 690 rendering defaults

The December 20 GSL build defaults to CCU concurrent resolve mode 0 and enables color-cache cleaning at draw flush points on Adreno 690 (`TU_A690_DRAW_SYNC`). The December 20 r2 update scopes the forced color-cache clean strictly to color render passes with active color attachments. The GSL changes also wait on the most recent submission when the staging command ring wraps. DeepSeek prepared the compatibility baseline and identified the targeted CCU clean. GPT integrated it with the project's ARM64X entry-table fix and validated all three client architectures.

The December 22 GSL and WDDM builds disable LRZ feedback across all Adreno 690 render paths (`has_lrz_feedback = False`). LRZ fast clear and direction tracking remain disabled, and the A690 waits before CCU maintenance and after compute dispatch remain in place. Per-draw color cache cleaning defaults to off. Set `TU_A690_DRAW_SYNC=1` to opt in to the fallback. An experimental direct WDDM backend (Qualcomm QCT 4.49, `-Backend wddm`) is maintained on the `wddm` branch.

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
checked 256 compute results and read back a 256 by 256 triangle. The hidden
window swapchain test checked successful presentation calls. Visible output,
games, long runs and Vulkan conformance remain unverified.


## December 23, 2026 backends

Both builds disable Adreno 690 LRZ feedback, fast clear and direction tracking, and default to `TU_A690_DRAW_SYNC=false`. The shader fixes include Akisaira’s [constant-load fix](https://github.com/gaokun3-dev/mesa/commit/eca2f80c) and [typed zero for undefined ir3 phi sources](https://github.com/gaokun3-dev/mesa/commit/40266521). Win32 WSI now propagates fence wait failures, skips failed frames, skips presentation after GetBuffer fails and synchronizes swapchain status under the acquire mutex. GSL preserves finite timeouts, checks ring waits against a five-second internal deadline and statically initializes the ring mutex. WDDM includes Bridge Cut #1 submission optimizations and swap-pop BO retirement with KMT destruction outside the retirement lock.

AC-powered SC8280XP / Adreno 690 results:

- 3DMark Steel Nomad Light Vulkan scored **1,009–1,030**, up to about **87%** of Qualcomm Vulkan 1.1 (**1,187**). With WDDM and `TU_A690_COMPUTE_WFI=0`, runs scored **1,024–1,027**.
- AnTuTu v12.0.4 in MuMu scored **1,330,974 total / 261,654 GPU / 239,621–246,644 UX** versus Qualcomm native **~1,338,000 / 293,114 / 206,388**.
- LuDaShi in MuMu scored **2,027,778–2,051,570 total / 1,458,787–1,481,437 GPU**.

Try `TU_DEBUG=gmem` for low-draw-count 2D or H5 games in Android emulators. For heavy mixed compute and graphics workloads, WDDM users can try `TU_A690_COMPUTE_WFI=0`. WDDM defaults to `true` and GSL always retains the post-dispatch wait.
