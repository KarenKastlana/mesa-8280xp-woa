# MESA — PROJECT_STATUS.md

> 历史记录。2026-12-16 已修复 ARM64X 的 x64 入口表。下文中的旧路径、DLL 大小及 DZN 双清单配置仅供追溯。当前构建与单 ICD 用法见 [README](../README.md)。

> 最后更新：2026-12-15  
> 目标平台：HUAWEI MateBook E Go / Qualcomm Snapdragon 8cx Gen 3（SC8280XP / Adreno 690）/ Windows 11 ARM64 Build 28000

---

## 1. 当前版本、构建形态与关键路径

- **Mesa 版本**：Mesa `26.3.1`（`Turnip Adreno (TM) 690`，Vulkan `1.3.363`，GSL 后端 `tu_knl_gsl.cc` 对接 `libgsluser.dll`）
- **源码目录**：`D:\Antigravity\turnip-8cx\src\mesa-26.3.1`
- **最新成品（ARM64X 单一混合 DLL，已验证）**：
  - DLL：`D:\Antigravity\turnip-8cx\build\turnip-arm64x\vulkan_freedreno.dll`（`13,588,480` 字节，单一 PE 同时包含原生 ARM64 与 ARM64EC 视图，同时服务 ARM64 与 x64 应用）
  - 单一 ICD 清单：`D:\Antigravity\turnip-8cx\build\turnip-arm64x\turnip_icd.json`
  - 构建工具链：VS 2022 Build Tools（`D:\VS2022BuildTools`，MSVC `14.44.35207`，`arm64` + `arm64ec`）+ `D:\LLVM\bin\clang-cl.exe` / `lld-link.exe`（`clang 23.1.7`）+ Windows SDK `10.0.26100.0`，通过 `lld-link /machine:arm64x` 链接 `turnip-msvc-arm64` 与 `turnip-msvc-arm64ec`
- **原 `llvm-mingw` ARM64 独立构建目录**：`D:\Antigravity\turnip-8cx\build\turnip-exp\src\freedreno\vulkan\vulkan_freedreno.dll`
- **已整合发布套件**：`D:\Antigravity\x2e-gpu-analysis\8cxGen3-GPU-Turnip-Suite-2026.zip`
  - `mesa_turnip/vulkan/` 已精简为单一 ARM64X `vulkan_freedreno.dll` + `turnip_icd.json` + 进程级启动器 `run-with-turnip.cmd` / `run-with-turnip-turbo.cmd`（已移除 12/5 旧版 `vulkan_freedreno_arm64ec.dll` / `vulkan_freedreno_x64.dll` 与冗余 JSON）；
  - `deploy_all.ps1`、`toolbox/Turnip_8cx_Toolbox.ps1`、`README.txt` 均已同步更新（工具箱新增 `[3] 隔离启动指定程序走 Turnip`，支持标准安全模式与 Turbo 跑分模式）。

---

## 2. 本阶段核心修复与源码改动清单

### 2.1 Windows 上游退出崩溃修复（`0xC0000005`）
- `src/util/u_thread.c`（`util_barrier_wait` 非 `pthread` 分支）：修复原上游实现无条件对所有等待线程 `return true;` 导致 `disk$` 多线程并发调用 `DeleteCriticalSection` 触发 `0xC0000005` 的竞态，改为仅最后一个释放线程返回 `true`。
- `src/util/u_queue.c`（`util_queue_finish_execute` / `util_queue_finish`）：将 `util_barrier_destroy(&barrier)` 移至 `util_queue_fence_wait` 等待全部线程退出后再执行，消除 `SleepConditionVariableCS` 唤醒重锁竞态（冷缓存 2/2 次 `catch_crash.exe` 均 `EXIT:0`）。

### 2.2 Adreno 690 画面修复与性能默认优化（零环境变量即生效）
- `src/freedreno/vulkan/tu_util.cc`：Windows 下未设置 `TU_DEBUG` 时默认启用 `sysmem`（彻底消除 3DMark 重负载 GMEM 花屏，可通过 `TU_DEBUG=none` 覆盖）。
- `src/freedreno/vulkan/tu_device.cc`：`gpu_id == 690` 默认启用 `TU_A690_NATIVE_REGS=true`（8 项高通原生 `magic_raw` 覆写：`0xAE00`/`0xB600`/`0x9600`/`0x8E04=0x00180000`/`0x9804`/`0x9805`/`0xBE04`/`0x8E01`）、`TU_DS_UBWC=true`（关闭 `broken_ds_ubwc_quirk`）、`TU_FIBERS_4X=true`、`TU_VSC_LARGE=true`，并将调优位 `tune_bits` 写入 `tu_device_get_cache_uuid` 实现自动缓存失效。
- `src/freedreno/ir3/ir3.c`：`TU_FORCE_THREAD128` 默认 `1`。
- `src/freedreno/vulkan/tu_cmd_buffer.cc`：`TU_CCU_CONCURRENT=2`（仅 sysmem）、`TU_A690_RB_8E09=true`、`TU_KEEP_LRZ_SUBPASS=true`、`TU_DEDUP_COMPUTE_MARKER=1`、`TU_CS_DIM_AUTO=1`。
- `src/freedreno/vulkan/tu_lrz.cc`：`TU_DISABLE_CONSERVATIVE_LRZ=true`。
- `src/freedreno/vulkan/tu_wsi.cc`：`TU_WSI_TILED=1`。

### 2.3 Eden 模拟器兼容性回退（保留按需环境变量开关）
- `TU_EARLY_PREAMBLE_PS`（`src/freedreno/vulkan/tu_device.cc`）默认值改回 `false`（默认开启会导致 Eden《超级马力欧 奥德赛》启动闪退）。
- `TU_MUTABLE_UBWC`（`src/freedreno/vulkan/tu_image.cc`）默认值改回 `false`（默认开启会导致 Eden《超级马力欧 奥德赛》红蓝通道反色）。
- 跑 3DMark 冲分时可通过 `run-with-turnip-turbo.cmd` 或工具箱 Turbo 模式按进程临时开启上述两项。

### 2.4 移植自 `strongtz/mesa` 与 `happyme531/mesa-turnip-windows` 的 7 项通用补丁
1. `977157a41a4`（`src/freedreno/vulkan/tu_device.cc`）：跳过 `VK_MEMORY_PROPERTY_HOST_COHERENT_BIT` 内存的冗余缓存维护。
2. `c78e9baf503`（`src/freedreno/vulkan/tu_pipeline.cc`）：GPL 动态描述符缺失 `variants[stage]` 空指针保护。
3. `02983d680ef`（`src/freedreno/vulkan/tu_formats.cc`）：允许 Cube 兼容图像使用 MSRTSS。
4. `b36897f`（`src/freedreno/vulkan/tu_dynamic_rendering.cc` / `tu_queue.cc`）：动态命令插入失败时释放 `util_dynarray` 并解锁 `submit_mutex`。
5. `85358ed54db`（`src/freedreno/ir3/ir3_disk_cache.cpp`）：移除 `#ifdef _WIN32 return;`，改用 `disk_cache_get_function_identifier` 正式启用 Windows IR3 着色器磁盘缓存。
6. `c00f23de340`（`src/freedreno/vulkan/tu_clear_blit.cc`）：大块对齐缓冲拷贝改用 `4096 × height` 2D 批处理。
7. `aee36f88326`（`src/vulkan/wsi/wsi_common.c`）：`present_timing.lock` 改用 `mtx_plain` 并校验初始化结果。

### 2.5 MSVC `clang-cl` / ARM64X 编译兼容补丁
- 适配文件：`src/util/u_atomic.h`、`u_math.c`、`xxhash.h`、`src/freedreno/ir3/ir3.h`、`ir3_shader.h`、`ir3_lexer.l`、`ir3_parser_support.c`、`instr-a3xx.h`、`src/freedreno/vulkan/tu_formats.h`、`tu_common.h`（MSVC `pthread_mutex`/`pthread_cond` 兼容层）、`tu_util.cc`（`timespec_get`）、`src/freedreno/common/freedreno_dev_info.c`、`freedreno_rd_output.[ch]`、`redump.h`、`src/compiler/isaspec/isaspec_decode_impl.c`、`src/vulkan/util/vk_dispatch_table_gen.py`、`vk_entrypoints_gen.py`。

---

## 3. 实机验证结果（已验证）

1. **基础基准（ARM64X 单 DLL，零环境变量）**：
   - `vk_bench.exe`：`EXIT:0`（`Turnip Adreno (TM) 690`，`838.2 GFLOPS`，`62.7 FPS` @ 1080p）
   - `wsi_bench.exe`：`EXIT:0`（`1148.2 FPS`，`0.87 ms/frame`，`present=0.01 ms`）
2. **OpenGL 4.6（Zink over Turnip）**：
   - `GLview Extensions Viewer 7.4`（64 位）3.0–4.5 测试 212–256 FPS 通过；Zink 底层走 `vulkan-1.dll` 自动受益于新版 ARM64X Turnip。
3. **Switch 模拟器（Eden ARM64，《超级马力欧 奥德赛》）**：
   - 零环境变量下正常启动、颜色正确、无闪退。
4. **3DMark Steel Nomad Light（Vulkan）**：
   - **画面与稳定性**：抓帧与实机显示均清晰无花屏（已彻底解决原 12/5 版 866 分花屏问题）；冷/热缓存均稳定 `EXIT:0` 无崩溃。
   - **3DMark UI 实测（ARM64X 单 DLL + `dzn_icd.x64.json` 放行，2026-12-15）**：
     - 归档结果：`3DMark-SteelNomadLight-1096-20261215141849.3dmark-result`（`deviceName = "Turnip Adreno (TM) 690"`, `backend = "vulkan"`, `RENDERING_ADAPTER`）；
     - 实测得分：**`1,096` 分（`8.12 FPS`）**，较 12/5 旧版 Turnip（`866` 分 / `6.42 FPS`）提升 **+26.5%**，几乎追平高通原厂 DX12（`1,108` 分）。
   - **窗口模式（2560×1440）**：
     - 默认安全兼容模式（ARM64X，零环境变量）：`7.68–7.83 FPS`（`EXIT:0`）；
     - Turbo 冲分模式（`TU_EARLY_PREAMBLE_PS=1` + `TU_MUTABLE_UBWC=1`，冷机）：**`8.23–8.25 FPS`（约 `1,112–1,114` 分）**，达到高通原生窗口模式（`8.3596 FPS` / 约 `1,128` 分）的 **~98.5%–98.7%**。
   - **全屏模式（2560×1600）**：
     - Turnip 约 `8.24 FPS` vs 高通原生 `9.2076 FPS`（约 `1,243` 分）；差距来源已确认为显示呈现路径差异（原生 `qcvkarm64xum.dll` 使用 `d3d12.dll + gsl_present` 零拷贝交换链及 `VK_EXT_full_screen_exclusive`，而 Turnip Windows WSI 走 D3D11/DXGI）。

---

## 4. 已知限制与后续方向

1. **3DMark UI 前端检测（已解决，零改代码）**：在用户环境变量 `VK_DRIVER_FILES` 与 `VK_ICD_FILENAMES` 中将单一 ARM64X `turnip_icd.json` 与微软兼容包 `dzn_icd.x64.json` 拼接（`C:\Program Files\Turnip\vulkan\turnip_icd.json;C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe\dzn_icd.x64.json`），即可让 x64 `adapter_info.exe` 返回 `vulkan11Supported: true` 放行 3DMark UI，而原生 ARM64 `3DMarkSteelNomad.exe` 自动跳过 `dzn_icd.x64.json` 直走 ARM64X Turnip（修改后需彻底重启 Steam）。
2. **Vulkan 版本号**：上游 `tu_device.cc` 将 Vulkan 1.4 限制为 `chip >= 7`（Adreno 7xx+），Adreno 690 锁定报告 `1.3.363`（但 `maintenance5`、`maintenance6`、`dynamicRenderingLocalRead` 等核心扩展已开放，不建议强改版本号）。
3. **社区 WDDM 后端适配范围**：`strongtz/mesa-turnip-windows` 与 `happyme531/mesa-turnip-windows` 的 `tu_knl_wddm.cc` 硬锁定 `QCT interface 4.50` + `chip 0x60c512`（Adreno X1-85），不可直接用于 SC8280XP / Adreno 690。
4. **后续天花板突破方向**：若要消除全屏 ~10% 差距或摆脱 `libgsluser.dll`，需逆向适配 `qcdxkm8280.sys` 的 WDDM 私有接口或实现 D3D12 共享纹理零拷贝 WSI。
