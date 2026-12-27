# Mesa Turnip for Snapdragon 8cx Gen 3

[GSL Stable](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261227) · [WDDM Preview](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261227) · [简体中文](README.zh-CN.md) · [Documentation](docs/README.md)

Mesa Vulkan 1.3 for Adreno 690 on Windows 11 on Arm. Keep the Qualcomm graphics driver installed. The packages include Zink for OpenGL.

## December 27, 2026 release

- Backports 17 fixes from Mesa 26.3.2, 26.3.3 and main, including Akisaira’s `e3a40700`.
- Adreno 690 enables LRZ fast clear, direction tracking and feedback by default. Turnip allocates LRZ fast-clear metadata for feedback and guards fast clear in secondary command buffers. `FD_LRZ_FLUSH` followed by WFI orders subsequent work.
- Win32 presentation propagates fence wait failures, skips failed frames and synchronizes swapchain status.
- WDDM Preview retains Bridge Cut #1 and swap-pop BO retirement, with KMT destruction outside the retirement lock. A single paging wait covers `MapGpuVirtualAddress` and `MakeResident`, improving BO allocation by 21–26% in the measured workload. Set `TU_WDDM_PROFILE=1` for paging metrics.
- WDDM enables Win32 external memory, semaphores and fences by default. `TU_WSI_NATIVE_PM=1` opts into the experimental native UBWC presentation path through `IPresentationManager`.

### Milestone benchmark results

- 3DMark Steel Nomad Light Vulkan · **1,039–1,041** at **7.70–7.72 FPS**, about **88%** of native **1,187**.
- MuMu LuDaShi · **2,173,588 total / 1,587,978 GPU**.
- MuMu AnTuTu · **1,330,974 total / 261,654 GPU / 246,644 UX**.

## Run one application

Download and extract a release ZIP, then drag the application onto `turnip/vulkan/run-with-turnip.cmd`. Select Vulkan in the application and check for **Turnip Adreno (TM) 690**. See the [installation guide](docs/INSTALL.md), [build guide](docs/BUILD.md) and [validation record](docs/EVIDENCE_INDEX.md).
