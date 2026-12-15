# MESA — ARCHIVE.md

1. **[已完成]** Turnip 最小用户态 PoC 验证（逆向 `libgsluser.dll` ABI，直驱 Adreno 690 `0x06090000`）。
2. **[已完成]** Mesa `26.3.1`（Turnip / Zink / DXVK `2.7.1` / vkd3d-proton `2.14.1`）编译与 `C:\Program Files\Turnip\` 分类重构部署、着色器缓存迁移、工具箱制作与发布包打包。
3. **[已完成]** Eden ARM64（《超级马力欧 奥德赛》1.3.0 + 简体中文修复）60 FPS 调优与兼容性验证（定位并回退 `TU_EARLY_PREAMBLE_PS` 闪退与 `TU_MUTABLE_UBWC` 红蓝反色）。
4. **[已完成]** 3DMark Steel Nomad Light 花屏消除与深度调优（Windows 默认 `sysmem` + A690 8 项原生 `magic_raw` 寄存器覆写 + `TU_DS_UBWC` / `TU_FORCE_THREAD128` 等，冷机窗口化达 `8.23–8.25 FPS` / 约 `1,112–1,114` 分，达到高通原生窗口模式 ~98.5% 水平）。
5. **[已完成]** 上游 Mesa Windows `util_barrier_wait` / `util_queue_finish` 退出竞态崩溃（`0xC0000005`）根因定位与修复（冷/热缓存均稳定 `EXIT:0`）。
6. **[已完成]** 移植 `strongtz/mesa` 与 `happyme531/mesa-turnip-windows` 的 7 项通用补丁（含 Windows IR3 磁盘缓存启用、大缓冲 2D 批处理拷贝、host-coherent 跳过冗余缓存维护等）。
7. **[已完成]** 搭建 VS 2022 Build Tools（MSVC 14.44 ARM64/ARM64EC）+ LLVM 23.1.7 工具链，成功编译并链接 **ARM64X 单一混合 `vulkan_freedreno.dll`**，整合进发布套件 `8cxGen3-GPU-Turnip-Suite-2026.zip` 并更新工具箱与进程级启动器。
