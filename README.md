# Pi Java 模拟器

<img src="assets/icon.png" width="128" alt="Pi Java 模拟器图标">

Pi Java 是面向 Nintendo Switch 自制软件环境的 J2ME / MIDP 模拟器。它可以加载 Java 手机游戏的 JAR，支持即时存档、按游戏设置按键和画面，并兼容部分 M3G、MascotCapsule Micro3D 和厂商扩展接口。

当前主分支源码为 **0.2.130-R53-f3d-V8-input**。30 和 60 帧档内置长按与双击的时序修正。[输入判定说明](docs/V8-INPUT-WINDOWS-CN.md)

[下载最新版](https://github.com/incuryou/PiJava/releases/tag/v0.2.130-R53-fix) · [English](README.en.md) · [使用说明](docs/USAGE.md) · [构建](docs/BUILDING.md) · [当前状态](docs/STATUS.md)

## 下载与开始使用

当前版本为 **0.2.130-R53-fix**。发行页提供 Switch GPU 版 NRO、独立 NSP 和公开源码包。NRO 从 Homebrew Menu 启动。NSP 安装后直接打开，沿用 Title ID `05004A324D450000`。[下载 R53-fix](https://github.com/incuryou/PiJava/releases/tag/v0.2.130-R53-fix)

1. 将你有权使用的游戏 JAR 放入 SD 卡的 `switch/j2me/games/`。
2. 在列表按 **A** 正常启动，按 **X** 继续该游戏的即时存档。按 **Y** 切换收藏和全部游戏，按 **−** 收藏选中项，按 **+** 打开搜索、重命名等操作。
3. 进入游戏后按 **L3** 打开菜单，使用 **L / R** 切换存档与退出、本游戏设置、按键映射和内存修改。
4. 旧即时存档仍放在 `switch/j2me/state/`。恢复时使用与存档匹配的原始 JAR。跨章节继承使用游戏内 RMS，完成后按 **A** 正常进入目标游戏。[存档和操作说明](docs/USAGE.md)

## R53-fix 更新

- 从同一次 Java 类库重编的实际产物生成 API 指纹和 M3G 类哈希，随包类库可通过 `--frozen-java` 直接核对和复用。
- 保留可继续执行的旧即时存档。旧存档里的活动栈帧如果停在已变化的方法，恢复会在应用存档前停止。
- 四份旧游戏即时存档在 Windows 宿主 VM 中恢复成功，首帧与存档一致，并继续完成绘制。Fit22 样本通过恢复、重存和再恢复。Switch NRO 与 NSP 已完成构建和内容校验，Switch 实机仍待测试。[完整更新与验证](docs/R53-fix.md)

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
