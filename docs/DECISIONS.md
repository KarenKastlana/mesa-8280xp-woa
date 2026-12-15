# MESA — DECISIONS.md

| 决策 | 依据 | 状态 |
| :--- | :--- | :--- |
| **采用 `Turnip + Zink` 作为开源图形栈，不移植 `Freedreno + d3d10umd`** | Turnip 已有现成 `tu_knl_gsl.cc` 桥接原厂 `libgsluser.dll`，无需替换内核或关闭 HVCI；Zink 直接提供 OpenGL 4.6 | **已定案** |
| **将 Turnip 部署于 `C:\Program Files\Turnip\` 并隔离 `qcom_ocl2026\`** | Turnip 依赖 `31.0.14.0` `libgsluser.dll` 的 `gsl_memdesc_t` ABI，必须与 `31.0.178.0` OpenCL 隔离共存 | **已定案** |
| **保留微软兼容包（`Dozen` / `GLon12`）作系统兜底，并在 `VK_DRIVER_FILES` 末尾追加 `dzn_icd.x64.json`** | 解决 32 位 x86 软件 OpenGL 兼容及 3DMark x64 `adapter_info.exe` LUID 探测失败问题 | **已定案** |
| **采用双 Vulkan 分工策略（`switch_vulkan.bat`）** | Eden / Vulkan 1.3 / OpenGL 4.6 走 Turnip `26.3.1`；3DMark / 重负载 Vulkan 1.1 走原生 `1.1.276` | **已定案** |
