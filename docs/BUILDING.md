# 构建 Pi Java 模拟器

当前公开源码版本为 `0.2.130-R53-f3d-V8-input`。源码、随包 Java 字节码和对应 Switch 产物的关系见[来源与校验](SOURCE_PROVENANCE.md)。

## Switch GPU 版 NRO

安装 devkitA64、libnx、switch-tools、Switch portlibs、deko3d 和 UAM。需要 FFmpeg 7.1 系列的 `avcodec61 / avformat61 / avutil59`，以及 `swresample`、`dav1d`、`bz2` 和 `z` 静态库。仓库提供字体和着色器资源。[devkitPro 安装指南](https://devkitpro.org/wiki/Getting_Started) · [依赖来源](DEPENDENCY-SOURCES.md)

```sh
export DEVKITPRO=/opt/devkitpro
python3 -B tools/check_switch_env.py
python3 -B tools/build.py --switch --frozen-java
```

NRO 输出为 `build/J2me-vm-0.2.130-R53-f3d-V8-input.nro`。加入 `--switch-cpu-only` 可生成纯 CPU 版。两种构建使用同一默认输出路径。

## 重编 Java 类库

使用 JDK 17，按 Java 8 字节码目标构建。生成的 API 指纹、已审阅类哈希和旧栈帧恢复表会随同一批类文件更新。[类库构建与即时存档](R53-JAVA-API-REBUILD-CN.md)

```sh
python3 -B tools/build.py --switch --javac /path/to/javac
```

## Linux 桌面诊断入口

需要 GCC / G++（C++17 / C11）和 Python 3。桌面入口以无窗口诊断为主，压缩音频通过兼容的 FFmpeg 动态库解码。

```sh
sh BUILD-R6-DESKTOP.sh
```

产物为 `build/j2mevm`。该脚本使用 V8 输入修正版桌面交付时的优化选项和冻结 Java 类库。使用 `python3 -B tools/build.py --frozen-java` 可构建默认配置，用于对照测试。两种配置在部分游戏的 60 帧档有性能差异。

## 独立 NSP

NSP 使用 Title ID `05004A324D450000`。打包使用对应构建的 Switch ELF、NACP 和生产 ROMFS，并需要 hacBrewPack 和你有权使用的私有打包输入。[NSP 打包和内容校验](../tools/nsp/README-CN.txt)

## 完整性检查

```sh
python3 -B tools/verify_source_manifest.py
python3 -B tools/verify_source_manifest.py --nro /path/to/downloaded-release.nro
```

建议校验公开源码 ZIP 的解压目录。Windows 上使用 Git 克隆时可加 `-c core.autocrlf=false`，保留清单记录的文件字节。重编 Java 类库和生成着色器可能更改源码树中的生成文件。
