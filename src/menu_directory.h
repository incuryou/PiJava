#pragma once
#include <cerrno>
#include <cstring>
#include <string>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

// Both games and save marks only need names and file types. Horizon supplies
// these in one directory read for a batch, including on FAT SD storage.
namespace menu_directory {
#ifdef __SWITCH__
template<class Visit>
bool batches(const std::string& directory, bool sizes, const Visit& visit) {
    FsFileSystem* fs = nullptr;
    char path[FS_MAX_PATH]{};
    FsDir handle{};
    const u32 flags = FsDirOpenMode_ReadFiles | FsDirOpenMode_ReadDirs |
                      (sizes ? 0u : u32(FsDirOpenMode_NoFileSize));
    if (fsdevTranslatePath(directory.c_str(), &fs, path) < 0 ||
        R_FAILED(fsFsOpenDirectory(fs,path,flags,&handle))) return false;
    std::vector<FsDirectoryEntry> batch(64);
    bool complete = false, valid = true;
    while (valid) {
        s64 count = 0;
        if (R_FAILED(fsDirRead(&handle,&count,batch.size(),batch.data())) ||
            count < 0 || size_t(count) > batch.size()) break;
        if (!count) { complete = true; break; }
        for (s64 i=0;i<count && valid;++i) {
            const auto& item=batch[size_t(i)];
            valid=visit(item.name,item.type==FsDirEntryType_File,item.file_size);
        }
    }
    fsDirClose(&handle);
    return complete;
}
#endif
template<class Visit>
bool entries(const std::string& directory, const Visit& visit) {
#ifdef __SWITCH__
    return batches(directory,false,[&](const char* name,bool regular,s64) {
        visit(name,regular);return true;
    });
#else
    DIR* dir = opendir(directory.c_str());
    if (!dir) return false;
    bool complete = false;
    for (;;) {
        errno = 0;
        const dirent* entry = readdir(dir);
        if (!entry) { complete = errno == 0; break; }
#ifdef _WIN32
        struct stat st{};
        bool regular = stat((directory + "/" + entry->d_name).c_str(), &st) == 0 && S_ISREG(st.st_mode);
#else
        bool regular = entry->d_type == DT_REG;
        if (entry->d_type == DT_UNKNOWN || entry->d_type == DT_LNK) {
            struct stat st{};
            regular = stat((directory + "/" + entry->d_name).c_str(), &st) == 0 && S_ISREG(st.st_mode);
        }
#endif
        visit(entry->d_name, regular);
    }
    return closedir(dir) == 0 && complete;
#endif
}
}
