# MESA — DECISIONS.md

> 历史记录。2026-12-16 已修复 ARM64X 的 x64 入口表。下文中的旧路径、DLL 大小及 DZN 双清单配置仅供追溯。当前构建与单 ICD 用法见 [README](../README.md)。

| 决策 | 依据 | 状态 |
| :--- | :--- | :--- |
| **采用 `Turnip + Zink` 作为开源图形栈，不移植 `Freedreno + d3d10umd`** | Turnip 通过 `tu_knl_gsl.cc` 桥接原厂 `libgsluser.dll`，无需替换内核或关闭 HVCI；Zink 直接提供 OpenGL 4.6 | **已定案** |
| **将 Turnip 部署于 `C:\Program Files\Turnip\` 并隔离 `qcom_ocl2026\`** | Turnip 依赖 `31.0.14.0` `libgsluser.dll` 的 `gsl_memdesc_t` ABI，必须与 `31.0.178.0` OpenCL 隔离共存 | **已定案** |
| **Vulkan 统一采用 ARM64X 单一混合 DLL（`vulkan_freedreno.dll` + `turnip_icd.json`）** | 消除原有三架构独立 DLL 的版本分裂与 x64/ARM64 加载冲突，一套 ICD 同时服务原生 ARM64 与 x64（DXVK/VKD3D）进程 | **已定案** |
| **默认关闭 `TU_EARLY_PREAMBLE_PS` 与 `TU_MUTABLE_UBWC`，改由 Turbo 启动器按需开启** | 两项激进优化会导致 Eden《超级马力欧 奥德赛》闪退或红蓝反色；默认关闭保障通用兼容，3DMark 冲分时用 `run-with-turnip-turbo.cmd` 或工具箱 Turbo 模式临时开启 | **已定案** |
| **保持 Adreno 690 上报 Vulkan `1.3.363`，不强改 `1.4`** | 上游 `tu_device.cc` 将 1.4 限制为 `chip >= 7`（A6xx 存在 `multiviewGeometryShader` 挂死等限制）；核心 1.4 扩展（`maintenance5`/`6` 等）已开放 | **已定案** |
| **不直接套用 `strongtz` / `happyme531` 的 WDDM 后端** | 其 `tu_knl_wddm.cc` 硬锁定 `QCT interface 4.50` + `chip 0x60c512`（Adreno X1-85），不兼容 8cx Gen 3 的 `qcdxkm8280.sys` | **已定案** |
