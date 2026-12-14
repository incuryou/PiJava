# Pi Java 模拟器

<img src="assets/icon.png" width="128" alt="Pi Java 模拟器图标">

Pi Java 是面向 Nintendo Switch 自制软件环境的 J2ME / MIDP 模拟器。它可以加载 Java 手机游戏的 JAR，支持即时存档、按游戏设置按键和画面，并兼容部分 M3G、MascotCapsule Micro3D 和厂商扩展接口。

**R53-fit12**（`0.2.130-R53-f3d-V8-menu-r4-fit12`）修正了读档后游戏提前运行，以及按住组合键时误解除暂停的问题。[验证范围](docs/STATUS.md)

[下载 R53-fit12](https://github.com/incuryou/PiJava/releases/tag/v0.2.130-R53-fit12) · [English](README.en.md) · [使用说明](docs/USAGE.md) · [构建](docs/BUILDING.md) · [当前状态](docs/STATUS.md)

## 下载与开始使用

发行页提供独立 NSP 和对应的公开源码包。安装后可直接启动，无需外置 NRO。**升级前请备份原安装包、游戏 JAR 和整个 `/switch/j2me/` 目录。** 本版沿用 Title ID `05004A324D450000`，安装可能替换旧版。带新暂停记录的即时档不能用 fit10 读取，回退时请用升级前的备份。

1. 将你有权使用的游戏 JAR 放入 SD 卡的 `switch/j2me/games/`。
2. 在列表按 **A** 正常启动，按 **X** 继续该游戏的即时存档。按 **Y** 切换收藏和全部游戏，按 **−** 收藏选中项，按 **+** 打开搜索、重命名等操作。
3. 进入游戏后按 **L3** 打开菜单，使用 **L / R** 切换存档与退出、本游戏设置、按键映射和内存修改。
4. 旧即时存档仍放在 `switch/j2me/state/`。恢复时使用与存档匹配的原始 JAR。跨章节继承使用游戏内 RMS，完成后按 **A** 正常进入目标游戏。[存档和操作说明](docs/USAGE.md)

## 即时读档与暂停

- 从列表按 **X** 或在 **L3 → 存档与退出** 中读档。游戏自主暂停时，由游戏请求恢复，开关菜单不会强制唤醒。
- 如果菜单提示「X 解除宿主暂停」，先松开 L3、其他按键并离开触摸屏，再单独新按 **X**。按住 X 只松开其他按键不会解除暂停。
- 宿主测试使用合成程序，不能代替实体 Switch 的安装、手柄和帧率测试。[构建与核验](docs/BUILDING.md) · [前版 R53-fix 说明](docs/R53-fix.md)

## 主要功能

- 游戏库支持收藏、搜索、中文重命名、排序和游玩记录。重命名修改列表显示名称，存档仍按 JAR 身份匹配。
- 按游戏保存遮罩、滤镜、旋转、速度、帧率显示和按键映射。提供 Native、30、60 三档速度设置，实际帧率取决于游戏和场景。
- GPU 版使用 deko3d，提供双线性、Scale2x、LCD、CRT、ScanlinesDX 五种显示滤镜和 CPU 后备路径。M3G 专用 GPU 路径取决于配置和游戏。
- 支持 Canvas / GameCanvas、2D 图像和文字绘制、部分 3D API、MIDI / WAV 和基于 FFmpeg 的压缩音频。主线程与宿主工作线程的分工见架构说明。[架构与路线](docs/ROADMAP.md)

## 从源码构建

需要 Python 3、devkitA64、libnx、Switch 工具和匹配的 portlibs。GPU 版还需要 deko3d 和 UAM。

```sh
DEVKITPRO=/opt/devkitpro python3 -B tools/build.py --switch --frozen-java
```

重编 Java 类库时使用 JDK 17，并去掉 `--frozen-java`。桌面诊断、纯 CPU 版、NSP 打包和源码校验见[构建说明](docs/BUILDING.md)。

## 界面预览与历史版本

| Fit41 主菜单 | Fit41 更多设置 |
|---|---|
| ![Fit41 主菜单宿主预览](docs/screenshots/fit41/main-menu.png) | ![Fit41 更多设置宿主预览](docs/screenshots/fit41/more-settings.png) |

上图来自 Fit41 的宿主界面预览。[Fit30 宿主回放和视频截图来源](docs/screenshots/fit30/README.md)

[R51](docs/R51.md) · [Fit41-menu7](docs/FIT41.md) · [Fit30](docs/FIT30.md) · [KeyUI6 / GPUF5 / Save1](https://github.com/incuryou/PiJava/releases/tag/v0.2.114-keyui6-gpuf5-save1) · [全部发布](https://github.com/incuryou/PiJava/releases)

项目自有代码采用 GPL-3.0-or-later。第三方代码、字体及素材遵循各自的许可与来源说明。[许可证](LICENSE) · [第三方清单](THIRD_PARTY.md) · [依赖源码](docs/DEPENDENCY-SOURCES.md) · [参与贡献](CONTRIBUTING.md)
