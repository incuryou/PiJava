# 构建 Pi Java 模拟器

当前公开源码版本为 `0.2.130-R53-f3d-V8-menu-r4-fit12`。源码、随包 Java 字节码和对应 Switch 产物的关系见[来源与校验](SOURCE_PROVENANCE.md)。

## Switch GPU 版 NRO

安装 devkitA64、libnx、switch-tools、Switch portlibs、deko3d 和 UAM。需要 FFmpeg 7.1 系列的 `avcodec61 / avformat61 / avutil59`，以及 `swresample`、`dav1d`、`bz2` 和 `z` 静态库。仓库提供字体和着色器资源。[devkitPro 安装指南](https://devkitpro.org/wiki/Getting_Started) · [依赖来源](DEPENDENCY-SOURCES.md)

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITA64="$DEVKITPRO/devkitA64"
export PATH="$DEVKITPRO/tools/bin:$DEVKITA64/bin:$PATH"
python3 -B tools/check_switch_env.py
python3 -B tools/build.py --switch --frozen-java
python3 -OO -B tools/verify_release.py
```

NRO 输出为 `build/J2me-vm-0.2.130-R53-f3d-V8-menu-r4-fit12.nro`。加入 `--switch-cpu-only` 可生成纯 CPU 版。两种构建使用同一默认输出路径。

## 重编 Java 类库

使用 JDK 17，按 Java 8 字节码目标构建。生成的 API 指纹、已审阅类哈希和旧栈帧恢复表会随同一批类文件更新。[类库构建与即时存档](R53-JAVA-API-REBUILD-CN.md)

```sh
python3 -B tools/build.py --switch --javac /path/to/javac
```

## Linux 桌面诊断入口

需要 GCC / G++（C++17 / C11）和 Python 3。桌面入口以无窗口诊断为主，压缩音频通过兼容的 FFmpeg 动态库解码。

```sh
bash tools/desktop-build.sh
```

产物为 `build/j2mevm`。该脚本会先创建构建目录，再核对冻结的 Java 类库。使用 `python3 -B tools/build.py --frozen-java` 可构建默认配置，用于对照测试。两种配置在部分游戏的 60 帧档有性能差异。

## 暂停和按键回归测试

在源码根目录运行。需要 Linux、Python 3、GCC/G++ 和完整 JDK（本次使用 OpenJDK 21）。第二条测试还读取 `$DEVKITPRO/libnx/include/switch/services/hid.h` 的按键定义。两个脚本自行编译合成 MIDlet；不需要游戏或玩家存档。输出需放在源码树外的全新目录。

```sh
OUT="$(mktemp -d)"
python3 -B tests/pause_snapshot/check.py "$PWD" "$OUT/pause"
python3 -B tests/hid_resume/check.py "$PWD" "$OUT/hid"
```

## 独立 NSP

NSP 使用 Title ID `05004A324D450000`。打包使用对应构建的 Switch ELF、NACP 和生产 ROMFS，并需要 hacBrewPack 和你有权使用的私有打包输入。[NSP 打包和内容校验](../tools/nsp/README-CN.txt)

## 完整性检查

```sh
python3 -B tools/verify_source_manifest.py
python3 -B tools/verify_source_manifest.py --nro build/J2me-vm-0.2.130-R53-f3d-V8-menu-r4-fit12.nro
```

先对全新解压的源码运行第一条命令。第二条用于采用同款工具链、以 `--switch --frozen-java` 构建后的 NRO；本次发行不单独附 NRO。Windows 上使用 Git 克隆时可加 `-c core.autocrlf=false`，保留清单记录的文件字节。重编 Java 类库和生成着色器可能更改源码树中的生成文件。
