# 给骁龙 8cx Gen 3 用的 Mesa Turnip 显卡驱动

[下载 GSL 正式版（Latest）](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261223) · [WDDM 实验预发行版（`wddm` 分支）](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261223) · [English](README.md) · [文档目录](docs/README.md) · [构建指南](docs/BUILD.md) · [验证记录](docs/EVIDENCE_INDEX.md)

**游戏提示需要 Vulkan 1.3，或者模拟器能打开却花屏、偏色？可以试试 Turnip。** 这个项目适用于搭载骁龙 8cx Gen 3（SC8280XP、Adreno 690）的 Windows 11 ARM 电脑。

我们在 Windows 上做了一层连接，让 Mesa 能通过高通原有的驱动调用 GPU。保留原厂驱动就能用，也可以先只给一个游戏试用。

![同一台 Adreno 690 设备上，高通原厂支持 Vulkan 1.1，微软兼容包支持 1.2，Mesa Turnip 支持 1.3。](docs/vulkan-zh.svg)

以我们的华为 MateBook E Go 为例，如果软件要求 Vulkan 1.3，高通原厂驱动和微软兼容包提供的版本都不够，Turnip 能满足这项要求。**版本提高能让软件用上更多图形功能，实际帧率和画面还要看具体应用。**

## 2026-12-23 发布

两版均关闭 Adreno 690 的 LRZ 反馈、快速清除和方向跟踪，默认 `TU_A690_DRAW_SYNC=false`。着色器修复来自 Akisaira 的[常量加载修复](https://github.com/gaokun3-dev/mesa/commit/eca2f80c)与 [ir3 未定义 phi 源的带类型零值修复](https://github.com/gaokun3-dev/mesa/commit/40266521)。Win32 WSI 传播 fence 等待错误，跳过失败帧，在 GetBuffer 失败后跳过 Present，并在 acquire mutex 下同步交换链状态。GSL 保留有限超时，检查使用五秒内部期限的环形缓冲区等待，并静态初始化环形缓冲区锁。WDDM 包含 Bridge Cut #1 提交优化和交换移除式 BO 回收，在回收锁外执行 KMT 销毁。

SC8280XP / Adreno 690 接电实测：

- 3DMark Steel Nomad Light Vulkan 为 **1,009–1,030**，最高约为高通 Vulkan 1.1（**1,187**）的 **87%**。WDDM 设置 `TU_A690_COMPUTE_WFI=0` 时为 **1,024–1,027**。
- MuMu 安兔兔 v12.0.4 为 **1,330,974 总分 / 261,654 GPU / 239,621–246,644 UX**，高通原生为 **约 1,338,000 / 293,114 / 206,388**。
- MuMu 鲁大师为 **2,027,778–2,051,570 总分 / 1,458,787–1,481,437 GPU**。

安卓模拟器中绘制调用较少的 2D 或 H5 游戏可试用 `TU_DEBUG=gmem`。计算和图形混合重负载可在 WDDM 下试用 `TU_A690_COMPUTE_WFI=0`，默认值为 `true`。GSL 始终保留计算分派后的等待。

## 我的软件能受益吗？

打开游戏或模拟器的「图形设置」，找一下「渲染器」或「图形 API」。

| 看到的选项 | 怎么用 |
| --- | --- |
| **Vulkan** | 选 Vulkan，用 Turnip 启动，看看之前花屏的地方是否恢复正常。 |
| **OpenGL** | 需要另外启用包里的 Zink。它通过 Vulkan 运行 OpenGL，测试机上支持 **OpenGL 4.6**。安装后在工具箱选 4，x64 应用选 D，ARM64 应用选 E。 |
| **只有 DirectX** | 单独打开 Turnip 开关不会生效。如果游戏也提供 Vulkan，请先切换到 Vulkan。 |

**举个例子，Eden 模拟器里的《超级马力欧 奥德赛》**。此前在 ARM64 版 Eden 上测试游戏 1.3.0 时，画面没有花屏，颜色正常，帧率仍能达到 **60 FPS**。我们排查过启动闪退、红蓝颜色颠倒的问题，最后把引发这些问题的两项实验优化默认关闭了。玩这款游戏时，建议在 Eden 里选 **Vulkan**，用**标准模式**启动，别开 Turbo。

## 先试一个应用

- **12 月 22 日 GSL 与 WDDM**在 Adreno 690 的所有渲染路径关闭 LRZ 反馈（`has_lrz_feedback = False`），继续关闭 LRZ 快速清除与方向追踪，保留 CCU 维护前和计算分派后的等待。逐绘制颜色缓存清理默认关闭，可用 `TU_A690_DRAW_SYNC=1` 启用。包含 Akisaira 的 `eca2f80c` 和 `40266521` 修复。
- **12 月 20 日 r2 性能基线**：保留修复 MuMu 偶发棋盘格花屏的 `TU_A690_DRAW_SYNC`（默认开启，无需额外环境变量），并将强制颜色缓存清理限定在含有效颜色附件的 Render Pass 内，同机 3DMark Steel Nomad Light 帧率提升 **+5.76%**（`6.953` → `7.354 FPS`）。
- **WDDM 实验预发行版**：基于 [`wddm` 分支](https://github.com/KarenKastlana/mesa-8280xp-woa/tree/wddm)（高通 QCT 4.49 直连，`-Backend wddm`）构建，包含上述全部 A690 修复、多线程 BO 回收修复、按需开启的 PM4 黑匣子日志（`TU_WDDM_FAILURE_LOG`），以及 Win32 外部时间线信号量与零中转直连共享 D3D12 2D 纹理导入（`TU_WDDM_EXTERNAL_SEMAPHORE=1`、`TU_WDDM_EXTERNAL_MEMORY=1`）。部分游戏/模拟器中 WDDM 帧率表现可能优于 GSL，欢迎按需对比测试。

1. 前往 [Releases 页面](https://github.com/KarenKastlana/mesa-8280xp-woa/releases) 下载 `mesa-turnip-26.3.1-8280xp-arm64x-20261223.zip`（GSL 正式版）或 `mesa-turnip-26.3.1-8280xp-arm64x-wddm-20261223.zip`（WDDM 实验版），完整解压。
2. 退出要测试的程序，把它的 **EXE 文件**拖到 `turnip\vulkan\run-with-turnip.cmd` 上。
3. 在程序的 Vulkan 设备信息中查看 GPU 名称。测试机显示 **Turnip Adreno (TM) 690**，Vulkan 版本为 **1.3.363**。

这种方式只影响本次启动的程序及其子进程。想先确认驱动是否生效，可以把 Vulkan Caps Viewer 的 EXE 拖到同一个脚本上。如果看到的是 `Microsoft Direct3D12`，当前选中的设备走的是微软兼容层。

## 安装与切换

运行 `Install-Turnip.bat`，按提示授予管理员权限。安装器将文件复制到 `C:\Program Files\Turnip`，并创建桌面工具箱快捷方式。

| 你想做什么 | 操作 |
| --- | --- |
| 只给个别应用使用 | 安装时输入 `N`，以后用工具箱选项 3 启动应用 |
| 为当前用户启用 Turnip | 安装时输入 `Y` 或直接回车，也可以用工具箱选项 1 |
| 恢复系统默认的 Vulkan 驱动选择 | 使用工具箱选项 2，再完全退出并重开应用及其启动器 |
| 卸载 | 先用工具箱选项 5 还原曾部署到游戏目录的文件，再运行 `Uninstall-Turnip.bat` |

如果你已经自定义过 Vulkan 或 Mesa 缓存环境变量，请先记下原值。全局开关会写入或清除这些变量，关闭时不会还原之前的自定义值。卸载器还会删除整个 `C:\Program Files\Turnip` 目录，请先保存自行添加的文件。

## 发布包里有什么

- **Turnip** 用一个 ARM64X 驱动文件同时支持 ARM64、ARM64EC 和 x64 应用。安装后，`VK_DRIVER_FILES` 和 `VK_ICD_FILENAMES` 都只需指向 `C:\Program Files\Turnip\vulkan\turnip_icd.json`。
- **Zink** 通过 Vulkan 运行 OpenGL。发布包提供 ARM64 和 ARM64EC 两套 OpenGL 库。工具箱选项 4 中，x64 应用选 D，ARM64 应用选 E。
- 工具箱还列有 DXVK 和 vkd3d-proton 的部署选项。这个 ZIP 未附带这两个组件。

## 在 8cx Gen 3 上的验证

测试机是搭载 8cx Gen 3 的华为 MateBook E Go：
- **12 月 22 日实测记录**中，MuMu 安兔兔 v12.0.4 无棋盘格花屏，总分 **1,330,974**，GPU **261,654**（Marooned **121,998**，Coastline **139,656**），UX **239,621**。GPU 分数提升 **32.5%**。赛尔号以 **2K、60/90 FPS** 运行，无棋盘格花屏。
- **12 月 20 日 r2 3DMark 基线**：在 3DMark Steel Nomad Light Vulkan 同机背靠背测试中（默认开启 `TU_A690_DRAW_SYNC`），GSL r2 平均帧率从初版的 `6.953 FPS`（1,002 分）提升至 **`7.354 FPS`（+5.76%）**；WDDM 实验版稳定完赛（**`6.97–7.29 FPS`**）。

这台电脑上的本地综合套件还完成了 3DMark Steel Nomad Light Vulkan 测试，成绩为 **1,082 分，8.02 FPS**。这次使用的 DLL 与 GitHub 发布包不同。[验证记录](docs/EVIDENCE_INDEX.md)列出了各版本的详细数据与哈希。

## 源码与贡献

[补丁](patches/mesa-26.3.1-8280xp-woa.patch)和 [mesa/](mesa/) 覆盖目录提供相同的源码改动。自行编译时，从 Mesa 26.3.1 原始源码开始，选择一种方式应用改动即可。

项目作者 **KarenKastlana**，共同作者 **Gemini**。**GPT（OpenAI Codex）** 参与 ARM64EC 入口表修复、构建自动化和 Vulkan 验证。

本项目基于 [Mesa](https://www.mesa3d.org/)，并采用了 [strongtz/mesa](https://github.com/strongtz/mesa)、[happyme531/mesa-turnip-windows](https://github.com/happyme531/mesa-turnip-windows) 以及 **Akisaira** 维护的 [gaokun3-dev/mesa](https://github.com/gaokun3-dev/mesa) 的部分改动。详细署名请参阅 [移植说明](docs/PORTING.md)，许可证请参阅上游 `docs/license.rst` 和各源码文件中的声明。
