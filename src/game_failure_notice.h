#pragma once
#include "startup_advice.h"
#include <cstdint>
#include <string_view>

namespace game_failure_notice {
enum class Cause : uint8_t { None, StartStalled, ConstructorStalled, PlayStalled, ExitStalled, Startup, Game, Restore, MissingClass, Storage, LegacyClockExit };
inline const char* message(Cause cause){
    switch(cause){
    case Cause::StartStalled:return "游戏启动未响应，已返回列表";
    case Cause::ConstructorStalled:return "游戏初始化未响应，已返回列表";
    case Cause::PlayStalled:return "游戏运行未响应，已返回列表";
    case Cause::ExitStalled:return "游戏退出未响应，已返回列表";
    case Cause::Startup:return "游戏启动失败，已返回列表";
    case Cause::Game:return "游戏运行出错，已返回列表";
    case Cause::Restore:return "即时存档恢复未完成，已返回列表";
    case Cause::MissingClass:return "找不到游戏所需的类，请检查 JAR 或模拟器日志";
    case Cause::Storage:return "游戏存档无法恢复，请检查 SD 卡和备份";
    case Cause::LegacyClockExit:return "游戏在当前日期启动后提前退出";
    default:return "";
    }
}
// These are VM-owned prefixes. Java exceptions are always prefixed with
// "uncaught", so their free-form detail cannot masquerade as a package fault.
inline Cause fatal_cause(std::string_view detail,bool restoring,bool in_game){
    if(restoring)return Cause::Restore;
    if(detail.rfind("class not found: ",0)==0||detail.rfind("class entry damaged: ",0)==0)
        return Cause::MissingClass;
    if(detail.rfind("存档恢复失败：",0)==0)return Cause::Storage;
    return in_game?Cause::Game:Cause::Startup;
}
inline bool can_suggest_compat(Cause cause,startup_advice::Mode advice,bool acted,bool has_target){
    using startup_advice::Mode;
    if(acted||!has_target||advice==Mode::Caution)return false;
    if(cause==Cause::StartStalled)return true;
    if(cause==Cause::LegacyClockExit)return advice==Mode::Fixed;
    // An unclassified exception isn't evidence that compatibility will help.
    return cause==Cause::Startup&&(advice==Mode::Fixed||advice==Mode::InputWait);
}
}
