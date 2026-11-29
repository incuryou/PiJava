#pragma once
#include <string>
// Generated from resolved JVM instructions and exception tables by tools/frozen/compare_methods.py.
namespace previous_api_frames {
inline constexpr const char* id="d84582134d50da6df3b0c44ce5f5f8ee224c10f736e64065bfe20f578e271284";
struct Method {const char *owner,*name,*descriptor;};
inline constexpr Method changed[] = {
    {"com/mascotcapsule/micro3d/v3/Graphics3D", "flush", "()V"},
    {"java/util/TimerQueue", "run", "()V"},
    {"javax/microedition/lcdui/game/LayerManager", "<init>", "()V"},
    {"javax/microedition/lcdui/game/LayerManager", "append", "(Ljavax/microedition/lcdui/game/Layer;)V"},
    {"javax/microedition/lcdui/game/LayerManager", "insert", "(Ljavax/microedition/lcdui/game/Layer;I)V"},
    {"javax/microedition/lcdui/game/LayerManager", "remove", "(Ljavax/microedition/lcdui/game/Layer;)V"},
    {"javax/microedition/lcdui/game/LayerManager", "removeIndex", "(I)V"},
    {"javax/microedition/lcdui/game/LayerManager", "getLayerAt", "(I)Ljavax/microedition/lcdui/game/Layer;"},
    {"javax/microedition/lcdui/game/LayerManager", "setViewWindow", "(IIII)V"},
    {"javax/microedition/lcdui/game/LayerManager", "paint", "(Ljavax/microedition/lcdui/Graphics;II)V"},
    {"javax/microedition/lcdui/game/TiledLayer", "<init>", "(IILjavax/microedition/lcdui/Image;II)V"},
    {"javax/microedition/lcdui/game/TiledLayer", "setCell", "(III)V"},
    {"javax/microedition/lcdui/game/TiledLayer", "getCell", "(II)I"},
    {"javax/microedition/lcdui/game/TiledLayer", "fillCells", "(IIIII)V"},
    {"javax/microedition/lcdui/game/TiledLayer", "createAnimatedTile", "(I)I"},
    {"javax/microedition/lcdui/game/TiledLayer", "setAnimatedTile", "(II)V"},
    {"javax/microedition/lcdui/game/TiledLayer", "getAnimatedTile", "(I)I"},
    {"javax/microedition/lcdui/game/TiledLayer", "setStaticTileSet", "(Ljavax/microedition/lcdui/Image;II)V"},
    {"javax/microedition/m3g/Graphics3D", "clear", "(Ljavax/microedition/m3g/Background;)V"},
    {"javax/microedition/media/NativePlayer$NativeVolumeControl", "setLevel", "(I)I"},
    {"javax/microedition/media/NativePlayer$NativeVolumeControl", "setMute", "(Z)V"},
    {"javax/microedition/media/NativePlayer", "realize", "()V"},
    {"javax/microedition/media/NativePlayer", "prefetch", "()V"},
    {"javax/microedition/media/NativePlayer", "start", "()V"},
    {"javax/microedition/media/NativePlayer", "stop", "()V"},
    {"javax/microedition/media/NativePlayer", "deallocate", "()V"},
    {"javax/microedition/media/NativePlayer", "close", "()V"},
    {"javax/microedition/media/NativePlayer", "setLoopCount", "(I)V"},
    {"javax/microedition/media/NativePlayer", "setMediaTime", "(J)J"},
    {"javax/microedition/media/NativePlayer", "addPlayerListener", "(Ljavax/microedition/media/PlayerListener;)V"},
    {"javax/microedition/media/NativePlayer", "removePlayerListener", "(Ljavax/microedition/media/PlayerListener;)V"},
    {"javax/microedition/media/NativePlayer", "notifyListeners", "(Ljava/lang/String;Ljava/lang/Object;)V"},
    {"javax/microedition/media/NativePlayer", "dispatchEnd", "(I)V"},
    {"javax/microedition/media/NativePlayer", "access$400", "(Ljavax/microedition/media/NativePlayer;)I"},
    {"javax/microedition/media/NativePlayer", "access$500", "(Ljavax/microedition/media/NativePlayer;Ljava/lang/String;Ljava/lang/Object;)V"},
    {"javax/microedition/media/SilentPlayer$SilentVolumeControl", "setLevel", "(I)I"},
    {"javax/microedition/media/SilentPlayer$SilentVolumeControl", "setMute", "(Z)V"},
    {"javax/microedition/media/SilentPlayer", "realize", "()V"},
    {"javax/microedition/media/SilentPlayer", "prefetch", "()V"},
    {"javax/microedition/media/SilentPlayer", "start", "()V"},
    {"javax/microedition/media/SilentPlayer", "stop", "()V"},
    {"javax/microedition/media/SilentPlayer", "deallocate", "()V"},
    {"javax/microedition/media/SilentPlayer", "close", "()V"},
    {"javax/microedition/media/SilentPlayer", "setLoopCount", "(I)V"},
    {"javax/microedition/media/SilentPlayer", "setMediaTime", "(J)J"},
    {"javax/microedition/media/SilentPlayer", "addPlayerListener", "(Ljavax/microedition/media/PlayerListener;)V"},
    {"javax/microedition/media/SilentPlayer", "removePlayerListener", "(Ljavax/microedition/media/PlayerListener;)V"},
    {"javax/microedition/media/SilentPlayer", "notifyListeners", "(Ljava/lang/String;Ljava/lang/Object;)V"},
    {"javax/microedition/media/SilentPlayer", "access$200", "(Ljavax/microedition/media/SilentPlayer;Ljava/lang/String;Ljava/lang/Object;)V"},
};
inline bool compatible(const std::string& owner,const std::string& name,const std::string& descriptor,int pc,int op_pc) {
    // The released timer wait/dispatch PCs, local slots, and handlers agree outside this interval.
    if(owner=="java/util/TimerQueue" && name=="run" && descriptor=="()V")
        return (pc<121 || pc>=169) && (op_pc<121 || op_pc>=169);
    for(const auto& method:changed)
        if(owner==method.owner && name==method.name && descriptor==method.descriptor)return false;
    return true;
}
}
