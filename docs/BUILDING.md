# 构建 Pi Java模拟器

当前公开源码为 **0.2.130 R51**，构建标识为 `0.2.130-R51-Fixes`。下面的脚本采用 R51 交接版的构建选项。

## Linux 桌面程序

需要 GCC/G++（C++17 / C11）、Python 3.10+；重编 Java 需要支持 `-source 8 -target 8` 的 JDK。默认路径的压缩音频运行库 ABI 为 FFmpeg 7.1 系列 avcodec61 / avformat61 / avutil59。桌面程序无窗口，用于开发诊断。

```sh
bash BUILD-R6-DESKTOP.sh
```

产物为 `build/j2mevm`。脚本的 `--frozen-java` 选项复用仓库自带的 Java API 字节码。开发时可以直接运行 `python3 -B tools/build.py` 重编 `java/` 并更新当前 API 清单。

## Switch NRO

安装 devkitA64、libnx、switch-tools 和 Switch portlibs。GPU 版还需要 deko3d 和 UAM。[devkitPro 安装指南](https://devkitpro.org/wiki/Getting_Started)

静态链接库包括 `avformat avcodec avutil swresample dav1d bz2 z` 及平台库。匹配的依赖源码、补丁、配方入口见 [DEPENDENCY-SOURCES.md](DEPENDENCY-SOURCES.md)。字体输入和着色器源码已在本树内；不需要 Nintendo 系统字体文件或商业游戏。

```sh
export DEVKITPRO=/opt/devkitpro
python3 -B tools/check_switch_env.py
bash BUILD-R6-DESKTOP.sh --switch
```

GPU 着色器通过 UAM 离线编译。构建输出为 `build/J2me-vm-0.2.130-R51-Fixes.nro`，NACP 显示短版本 `130-R51-Fix`。纯 CPU 版使用下列命令，输出到同一路径。

```sh
bash BUILD-R6-DESKTOP.sh --switch --switch-cpu-only
```

## NSP

项目的独立 NSP 使用 Title ID `05004A324D450000`。打包需自行准备 hacBrewPack 和有权使用的输入。[打包工具说明](../tools/nsp/README-CN.txt)

## 源码完整性

```sh
python3 -B tools/verify_source_manifest.py
```

清单记录当前公开树的文件哈希。建议在构建前验证，因为 Java 重编和着色器生成会写入部分运行时资源。[源码来源与校验说明](SOURCE_PROVENANCE.md)
