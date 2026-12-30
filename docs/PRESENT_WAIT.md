# Win32 present IDs and waits

Both release builds enable `VK_KHR_present_id` and `VK_KHR_present_wait` together by default. Set `TU_WSI_PRESENT_WAIT=0` on GSL or `TU_WDDM_PRESENT_WAIT=0` on WDDM before instance creation to hide both extensions and features. DXGI and GDI are available on both backends. Native PM cases require WDDM.

## Completion and timing

Turnip uses the Win32 software WSI interface for GPU-rendered images. Common WSI passes each swapchain's ID to Win32. Both the worker and synchronous paths wait for the image submission fence, then call DXGI Present, IPresentationManager Present or the GDI copy. A successful native call publishes the ID under the same lock used for image acquisition. This measures delivery to the presentation engine. Exact panel scanout time is unknown. See [vkWaitForPresentKHR](https://docs.vulkan.org/refpages/latest/refpages/source/vkWaitForPresentKHR.html).

Each image carries its own queue link. A large swapchain cannot bypass older presents by filling a fixed ring. A zero ID leaves the completed value unchanged. Waiting for an earlier ID succeeds after a later one completes. Pending waits check the monotonic deadline, device and window state on wakeup and at most 50 ms apart before OS scheduling delays. Join application waiters before destroying a swapchain.

## Why the device reports Vulkan 1.3.363

The instance ceiling in `tu_device.cc` is 1.4.363. The physical device property selects 1.3 for chips below generation 7. The WDDM kernel interface does not choose this version.

* Vulkan 1.4 [requires at least seven bound descriptor sets](https://docs.vulkan.org/spec/latest/chapters/limits.html#limits-maxBoundDescriptorSets). In Mesa 26.3.1 the A6xx SP and HLSQ graphics and compute bindless base arrays each have five entries in `src/freedreno/registers/adreno/a6xx.xml`. Turnip reserves one by default and reports four. Even all five fall short. The existing backend has no implementation for mapping seven independent sets onto these slots.
* Vulkan 1.4 also [requires storageBuffer8BitAccess](https://docs.vulkan.org/spec/latest/chapters/features.html#features-requirements). A690 inherits `a6xx_gen4` in `freedreno_devices.py`. It has 16-bit storage and INT8 arithmetic, but lacks the Mesa `storage_8bit` capability controlling the R8 SSBO descriptor and compiler path. This driver limitation alone does not establish whether silicon can perform every required access.

## Child windows and transient memory

With `TU_WSI_NATIVE_PM=1`, an opaque RGBA8 UNORM swapchain on a same-process layered, transparent child HWND can use native UBWC buffers. The visual attaches to the child. The original BGRA top-level path remains available. The client size must match. Color attachment usage is required. Transfer source, transfer destination, sampled and input attachment usage are optional. Storage and all other usage bits exclude native PM. Unsupported layouts or failed initialization fall back to normal Win32 presentation. Check for `backend=Native-PM` and `blit=0` with `TU_WSI_INFO=1`. Presentation buffer availability can limit throughput at high frame rates.

WDDM keeps up to six mapped private type-0 allocations per 64 KiB size class through 256 KiB. They become reusable only after completion on every queue and are cleared on reuse. Set `TU_WDDM_BO_CACHE=0` to disable reuse for comparison and `TU_WDDM_PROFILE=1` for paging statistics.

## Live test

Compile [wddm_present_test.cpp](https://github.com/KarenKastlana/mesa-8280xp-woa/blob/v26.3.1-8280xp-arm64x-wddm-20261230/scripts/wddm_present_test.cpp) as C++17 against the Mesa Vulkan headers, User32 and the Vulkan loader import library for each target. Select the build's relative-path ICD using process-local `VK_DRIVER_FILES` and `VK_ICD_FILENAMES`. Use a visible desktop and a 12-second process watchdog. Set `TU_WSI_INFO=1` to check which backend actually ran. Start each row with unrelated Turnip overrides cleared.

| Argument | Additional environment | Check |
| --- | --- | --- |
| none | none | D3D11 flip FIFO, resize |
| `--child` | `TU_WSI_NATIVE_PM=1` | 2305 × 1441 RGBA8 layered child, native PM, resize |
| `--child 23` | `TU_WSI_NATIVE_PM=1` | Native PM with both transfer bits and sampled usage |
| `--child 151` | `TU_WSI_NATIVE_PM=1` | Same with input attachment usage |
| `--lost` | none | Destroyed HWND |
| `--sync` | `TU_WSI_SYNC=1` | Synchronous presentation |
| none | `TU_WSI_GDI=1` | GDI direct DIB |
| none | `TU_WSI_NATIVE_PM=1` | Native PM with UBWC, zero blits |
| `--disabled` | `TU_WSI_PRESENT_WAIT=0` (GSL) or `TU_WDDM_PRESENT_WAIT=0` (WDDM) | Extension, feature and device command absent, ordinary presents work |
| `--burst` | none | 20-image mailbox FIFO ordering under a blocked submission |

For the child test embed [the compatibility manifest](https://github.com/KarenKastlana/mesa-8280xp-woa/blob/v26.3.1-8280xp-arm64x-wddm-20261230/scripts/wddm_present_test.manifest) using the linker options `/MANIFEST:EMBED /MANIFESTINPUT:wddm_present_test.manifest`. The test checks that Windows retained the layered style. The optional child argument changes the requested usage mask. Check the log for `PM candidate=1` and `backend=Native-PM`. These presentation tests do not validate shader reads.

The asynchronous tests hold GPU work behind a timeline semaphore. They check zero and 5 ms waits before signaling it, then infinite and finite success, sparse 64-bit IDs and ID zero. A second blocked submission stays pending while resize or window destruction interrupts a waiter.

On SC8280XP on 2026-12-28, ARM64, ARM64EC and x64 each passed all seven rows. The 15 finite timeout measurements ranged from 5.279 to 14.801 ms. All 59 existing regression processes passed, including the LRZ suite (15 cases) and 2,000 mixed submissions. These are targeted tests. No full Vulkan CTS run was performed.
