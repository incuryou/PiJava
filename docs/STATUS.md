# 当前状态

当前主分支源码为 **0.2.130-R53-f3d-V8-input**。30 和 60 帧档内置长按与双击的时序修正。[输入判定说明](docs/V8-INPUT-WINDOWS-CN.md)

当前发布版本为 **0.2.130-R53-fix**。本版将 Java 重编后的 API 指纹、M3G 类哈希与实际类文件绑定，并增加对已知旧 API 的恢复检查。[R53-fix 更新](R53-fix.md) · [下载](https://github.com/incuryou/PiJava/releases/tag/v0.2.130-R53-fix)

| 验证范围 | 结果 |
|---|---|
| Java 类库 | JDK 17 重编产生 337 个类，其中 27 个类的字节发生变化。全部 333 个 M3G 哈希与实际的已审阅类文件一致。 |
| 存档与菜单 | Windows 宿主 VM 恢复四份旧游戏即时存档并继续绘制。Fit22 样本恢复、重存和再恢复通过。已检查主菜单与游戏内四页的控制器，以及设置、存档和游戏切换的组合。 |
| Switch 产物 | GPU NRO 和独立 NSP 使用同一 ELF 与 353 项生产 ROMFS 资源。构建和包内容校验通过。 |
| 实体 Switch | 安装、键盘弹窗、触屏、GPU 呈现和实机存档恢复仍待设备测试。 |

[源码来源与校验](SOURCE_PROVENANCE.md) · [架构和后续路线](ROADMAP.md)
