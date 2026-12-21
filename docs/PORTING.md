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

The December 21 GSL and WDDM builds fix an Adreno 690 GPU hang observed in MuMu / AnTuTu 3D by disabling `enable_lrz_fast_clear`, `has_lrz_dir_tracking`, and sysmem-only LRZ feedback (`TU_A690_SYSMEM_LRZ_FEEDBACK`, default off) while preserving GMEM/binning LRZ feedback, UBWC, and the shader cache, and adding A690 waits before CCU maintenance and after compute dispatch. An experimental direct WDDM backend (Qualcomm QCT 4.49, `-Backend wddm`) is maintained on the `wddm` branch.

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
