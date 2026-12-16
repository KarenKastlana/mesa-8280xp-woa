# MESA — NEXT_TASK.md

> 历史记录。2026-12-16 已修复 ARM64X 的 x64 入口表。下文中的旧路径、DLL 大小及 DZN 双清单配置仅供追溯。当前构建与单 ICD 用法见 [README](../README.md)。

## 当前阶段结论：Mesa 26.3.1 Turnip (ARM64X) 实用路线已基本收工

### 已完成目标
- 3DMark Steel Nomad Light 花屏消除、退出崩溃修复与窗口化性能追平原生（~98.5%）；
- Eden 模拟器兼容性回退验证；
- 上游 7 项通用补丁合入（含 Windows IR3 磁盘缓存启用）；
- ARM64X 单一混合 DLL 构建、工具箱整合与 GitHub 仓库（`KarenKastlana/mesa-8280xp-woa`）同步。

### 后续可选探索方向（高门槛，按需启动）
1. **全屏呈现零拷贝优化**：研究在 Windows WSI 中实现类似原生的 D3D12 共享纹理呈现与 `VK_EXT_full_screen_exclusive`，以消除全屏模式约 10% 的帧率差距（`8.24` vs 原生 `9.21 FPS`）。
2. **直连 WDDM KMD 探索**：若未来需脱离 `libgsluser.dll`，可先探测 `qcdxkm8280.sys` 的 QCT 私有接口版本，评估将 `tu_knl_wddm.cc` 从 X1-85（4.50）适配到 8cx Gen 3（A690）的可行性。
