#pragma once
#include "game_icon_pixels.h"
#include <cerrno>
#include <cstdio>
#include <string>

namespace menu_metadata {
enum class ReadState { Pending, Ready, Absent, Invalid, IoError, Changed, Cancelled };
constexpr uint8_t Title=1, Icon=2;
struct FileIdentity {
    std::string path;
    uint64_t size=uint64_t(-1);
    int64_t mtime=0;
};
inline bool operator==(const FileIdentity& a,const FileIdentity& b) {
    return a.path==b.path && a.size==b.size && a.mtime==b.mtime;
}
inline bool operator!=(const FileIdentity& a,const FileIdentity& b) { return !(a==b); }
inline bool terminal(ReadState state) {
    return state==ReadState::Ready || state==ReadState::Absent || state==ReadState::Invalid;
}
struct IconResult { ReadState state=ReadState::Pending; game_icons::Ptr pixels; int os_error=0; };
struct ManifestResult { ReadState state=ReadState::Pending; std::string text; int os_error=0; };

namespace detail {
// Capture errno at the failing operation, never from a previous successful one.
// EOF without an OS error is malformed input, not a transient I/O failure.
struct File {
    FILE* handle=nullptr;
    int os_error=0;
    explicit File(const std::string& path) {
        errno=0; handle=std::fopen(path.c_str(),"rb");
        if(!handle) os_error=errno?errno:EIO;
    }
    File(const File&)=delete;
    File& operator=(const File&)=delete;
    ~File() { close(); }
    bool seek(long offset,int origin) {
        errno=0;
        if(!std::fseek(handle,offset,origin)) return true;
        os_error=errno?errno:EIO; return false;
    }
    long tell() {
        errno=0; const long size=std::ftell(handle);
        if(size<0) os_error=errno?errno:EIO;
        return size;
    }
    bool read(void* data,size_t size) {
        if(!size) return true;
        errno=0; const size_t count=std::fread(data,1,size,handle);
        if(count==size) return true;
        if(errno || std::ferror(handle)) os_error=errno?errno:EIO;
        return false;
    }
    void close() {
        if(!handle) return;
        FILE* file=handle; handle=nullptr; errno=0;
        if(std::fclose(file)) os_error=errno?errno:EIO;
    }
};
}
}
