#pragma once
#include <cerrno>
#include <string>
#include <sys/stat.h>

// Presentation only. Match the archive loader's own failure codes at the
// beginning, never arbitrary path/entry text. Do not retry a rejected package
// as a VM compatibility problem or call it an unreadable save.
namespace launch_archive {
inline constexpr const char* limit="游戏文件超出加载上限";
inline constexpr const char* damaged="游戏包校验失败，请重新复制游戏文件";
inline constexpr const char* no_midlet="未找到可启动的 MIDlet，请检查游戏包";
inline constexpr const char* missing_class="缺少启动类，请检查 JAR 和 JAD 文件";
inline const char* read_notice(const std::string& path,const std::string& reason) {
    if(reason.rfind("JAR resource budget exceeded:",0)==0)return limit;
    // A failed open by itself does not distinguish a missing path from an
    // inaccessible SD card. This extra probe is only on the error path.
    struct stat st{};
    if(stat(path.c_str(),&st)!=0&&errno==ENOENT)return "找不到游戏文件，请检查游戏目录";
    return "无法读取游戏文件，请检查 SD 卡";
}
inline const char* unpack_notice(const std::string& reason) {
    if(reason.rfind("JAR resource budget exceeded:",0)==0)return limit;
    if(reason.rfind("Symbian SIS/SISX package is not a Java JAR",0)==0 ||
       reason=="zip ZIP64 unsupported" || reason=="zip split archive unsupported" ||
       reason=="zip split entry unsupported" || reason.rfind("zip encryption unsupported: ",0)==0 ||
       reason.rfind("zip method unsupported: ",0)==0)
        return "不支持此游戏包格式，请使用 Java ME JAR";
    if(reason.rfind("zip CRC mismatch: ",0)==0)return damaged;
    if(reason=="zip central header truncated" || reason=="zip central name truncated" ||
       reason.rfind("zip local name truncated: ",0)==0 || reason.rfind("zip data truncated: ",0)==0)
        return "游戏包不完整，请重新复制游戏文件";
    // In particular, a missing end directory can also mean ZIP64, not
    // necessarily data loss. Never tell the user to delete or rewrite a save.
    return "无法识别游戏包，请检查 JAR 文件";
}
}
