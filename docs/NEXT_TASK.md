# MESA — NEXT_TASK.md

## 唯一下一任务：评估是否基于新版 Mesa 源码重建工作区，以排查 Adreno 690 Turnip 重负载渲染（UBWC/LRZ）与 `deviceLUID` 适配

### 执行边界
- 保持 `C:\Program Files\Turnip\` 当前可正常跑 60fps Eden 的 `26.3.1` 部署不动，所有新编译/测试在独立目录隔离验证。
- 不修改 `qcdxkm8280.sys` 内核与 `C:\Windows\System32\libgsluser.dll`（`31.0.14.0`）。

### 执行步骤
1. 若用户计划继续 Mesa 二次开发：先确认本地是否另有 `mesa` 源码备份，或重新拉取 Mesa Turnip Windows 仓库至新目录。
2. 针对 Adreno 690 在重负载 PBR/体积光下的花屏，使用 `TU_DEBUG`（只读环境变量对照）验证是 UBWC 还是 LRZ 导致，并评估 Turnip 上游新版本是否已改善 A690 支持与 `deviceLUIDValid` 上报。
