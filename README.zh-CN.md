# Mesa Turnip for Snapdragon 8cx Gen 3

[下载 Windows ARM64 版](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261216) · [English](README.md) · [文档目录](docs/README.md) · [构建指南](docs/BUILD.md) · [验证记录](docs/EVIDENCE_INDEX.md)

这个项目把 Mesa 的 Turnip Vulkan 驱动移植到 Windows 11 on Arm，目标设备是搭载 **骁龙 8cx Gen 3（SC8280XP，Adreno 690）** 的电脑。

Turnip 通过高通驱动提供的 `libgsluser.dll` 访问 GPU。请保留设备原有的高通驱动。项目提供的 ARM64X DLL 可以同时供 ARM64、ARM64EC 和 x64 应用使用，三种程序共用一份 Vulkan 驱动清单。

## 先试一个应用

1. 下载发布页 Assets 中的 `mesa-turnip-26.3.1-8280xp-arm64x-20261216.zip`，完整解压。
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

- **Turnip** 提供 Vulkan。安装后，`VK_DRIVER_FILES` 和 `VK_ICD_FILENAMES` 都只需指向 `C:\Program Files\Turnip\vulkan\turnip_icd.json`。
- **Zink** 通过 Vulkan 运行 OpenGL。发布包提供 ARM64 和 ARM64EC 两套 OpenGL 库。工具箱选项 4 中，x64 应用选 D，ARM64 应用选 E。
- 工具箱还列有 DXVK 和 vkd3d-proton 的部署选项。这个 ZIP 未附带这两个组件。

## 在 8cx Gen 3 上的验证

我们从 2026 年 12 月 16 日的 GitHub 发布包中解压驱动，用 ARM64、ARM64EC 和 x64 三种程序分别完成了 Vulkan 计算与渲染测试。

测试机是搭载 8cx Gen 3 的华为 MateBook E Go。这台电脑上的本地综合套件还完成了 3DMark Steel Nomad Light Vulkan 测试，成绩为 **1,082 分，8.02 FPS**。这次使用的 DLL 与 GitHub 发布包不同。[验证记录](docs/EVIDENCE_INDEX.md)列出了两个版本的区别。

## 源码与贡献

[补丁](patches/mesa-26.3.1-8280xp-woa.patch)和 [mesa/](mesa/) 覆盖目录提供相同的 57 个文件变更。自行编译时，从 Mesa 26.3.1 原始源码开始，选择一种方式应用改动即可。

项目作者 **KarenKastlana**，共同作者 **Gemini**。**GPT（OpenAI Codex）** 参与 ARM64EC 入口表修复、构建自动化和 Vulkan 验证。

本项目基于 [Mesa](https://www.mesa3d.org/)，并采用了 [strongtz/mesa](https://github.com/strongtz/mesa) 和 [happyme531/mesa-turnip-windows](https://github.com/happyme531/mesa-turnip-windows) 的部分改动。许可证请参阅上游 `docs/license.rst` 和各源码文件中的声明。
