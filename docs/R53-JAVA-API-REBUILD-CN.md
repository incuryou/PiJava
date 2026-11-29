# 0.2.130-R53-fix 的类库构建与即时存档

常规构建用 javac 重编 Java 8 类库，并从同一批 `.class` 生成 API 清单、VM 使用的指纹和已审阅类的哈希。使用 `--frozen-java` 可直接使用包内类库，构建会先核对它与元数据是否一致。

重编会与原版 R53 的类库比较。旧即时存档中的活动栈帧须能在新类库中安全继续执行。存档含有改变的类布局或执行位置时，恢复会在应用状态前拒绝。原有的 R48 和无 API 标签的 J2S5 检查继续生效。来自其他自编译类库的存档需要相同的 API 指纹。

Java 源文件偏离审阅过的集合时，M3G 整体加速回退。与原版逐字节相同的白名单类仍可绑定原先的兼容处理。

使用 JDK 17 重编并构建 Switch NRO 的命令为 `python tools/build.py --switch --javac /path/to/javac`。需要 devkitA64、libnx、deko3d、Switch 工具与对应的 FFmpeg portlibs。
