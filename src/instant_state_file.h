#pragma once

#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <string>
#include <memory>
#include <new>
#include <sys/stat.h>

// Keep a complete old record until the replacement commits. FAT may reject
// replacement with EEXIST; a missing main file recovers the journal on load.
namespace instant_state_file {
enum class Status { missing, readable, error };
inline Status status(const std::string& path) {
    errno = 0;
#ifdef __SWITCH__
    // FAT on Switch has no Unix chmod bits; stat() avoids fopen+fgetc+fclose overhead.
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return errno == ENOENT ? Status::missing : Status::error;
    return S_ISREG(st.st_mode) ? Status::readable : Status::error;
#else
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return errno == ENOENT ? Status::missing : Status::error;
    std::fgetc(f);
    bool failed = std::ferror(f) != 0;
    failed = std::fclose(f) != 0 || failed;
    return failed ? Status::error : Status::readable;
#endif
}
inline int rename_file(const std::string& a, const std::string& b) {
#ifdef INSTANT_STATE_RENAME
    return INSTANT_STATE_RENAME(a.c_str(), b.c_str());
#else
    return std::rename(a.c_str(), b.c_str());
#endif
}
inline int close_output(FILE* f) {
#ifdef INSTANT_STATE_CLOSE
    return INSTANT_STATE_CLOSE(f);
#else
    return std::fclose(f);
#endif
}
inline size_t write_output(const std::string& bytes, FILE* f) {
#ifdef INSTANT_STATE_WRITE
    return INSTANT_STATE_WRITE(bytes.data(), 1, bytes.size(), f);
#else
    return std::fwrite(bytes.data(), 1, bytes.size(), f);
#endif
}
inline int flush_output(FILE* f) {
#ifdef INSTANT_STATE_FLUSH
    return INSTANT_STATE_FLUSH(f);
#else
    return std::fflush(f);
#endif
}
inline bool read_prefix(const std::string& path, char* out, size_t cap, size_t& got, bool& missing) {
    got = 0;
    errno = 0;
    FILE* f = std::fopen(path.c_str(), "rb");
    missing = !f && errno == ENOENT;
    if (!f) return false;
    got = std::fread(out, 1, cap, f);
    bool failed = std::ferror(f) != 0;
    failed = std::fclose(f) != 0 || failed;
    return !failed;
}
inline bool read(const std::string& path, std::string& bytes, bool& missing) {
    errno = 0;
    FILE* f = std::fopen(path.c_str(), "rb");
    missing = !f && errno == ENOENT;
    if (!f) return false;
    // Bound malformed files before allocating their full contents.
    constexpr size_t limit = 256u * 1024u * 1024u;
    std::string result;
    struct stat st{};
#ifdef __SWITCH__
    size_t block_size = 524288;
#else
    size_t block_size = 262144;
#endif
    if (stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        if (uint64_t(st.st_size) > limit) { std::fclose(f); return false; }
        result.reserve(size_t(st.st_size));
        if (size_t(st.st_size) < block_size) block_size = size_t(st.st_size);
    }
    // fread initializes exactly the n bytes appended. Retain the streaming
    // limit for unknown sizes and files which grow after stat.
    std::unique_ptr<char[]> block(new (std::nothrow) char[block_size]);
    if (!block) { std::fclose(f); return false; }
    std::setvbuf(f, nullptr, _IONBF, 0);
    size_t n;
    bool too_large = false;
    while ((n = std::fread(block.get(), 1, block_size, f)) != 0) {
        if (n > limit - result.size()) { too_large = true; break; }
        result.append(block.get(), n);
    }
    bool failed = std::ferror(f) != 0 || too_large;
    failed = std::fclose(f) != 0 || failed;
    if (failed) return false;
    bytes.swap(result);
    return true;
}
inline bool load(const std::string& path, std::string& bytes) {
    bool missing = false;
    if (read(path, bytes, missing)) return true;
    return missing && read(path + ".previous", bytes, missing);
}
inline bool save(const std::string& path, const std::string& bytes) {
    if (path.empty() || path.find('\0') != std::string::npos) return false;
    const std::string old = path + ".previous", tmp = path + ".tmp";
    Status main = status(path);
    if (main == Status::error) return false;
    if (main == Status::missing) {
        Status prior = status(old);
        if (prior == Status::error ||
            (prior == Status::readable && rename_file(old, path) != 0)) return false;
    }
    const size_t buf_cap = bytes.size() < 65536u ? 65536u : (bytes.size() > 1048576u ? 1048576u : bytes.size());
    std::unique_ptr<char[]> io_buf(new (std::nothrow) char[buf_cap]);
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    // Buffering is optional. Low memory must not truncate a valid primary.
    if (io_buf) (void)std::setvbuf(f, io_buf.get(), _IOFBF, buf_cap);
    else (void)std::setvbuf(f, nullptr, _IONBF, 0);
    bool failed = write_output(bytes, f) != bytes.size();
    failed = flush_output(f) != 0 || failed;
    failed = close_output(f) != 0 || failed;
    if (failed) { std::remove(tmp.c_str()); return false; }
    bool used_journal = false;
#if defined(__SWITCH__) && !defined(INSTANT_STATE_RENAME)
    if (main == Status::readable) {
        // Switch SD FAT always rejects rename over an existing file with EEXIST.
        // Skip the guaranteed-failing rename and swap via the .previous journal directly.
        bool committed = false;
        Status prior = status(old);
        bool ready = prior == Status::missing ||
            (prior == Status::readable && std::remove(old.c_str()) == 0);
        if (ready && rename_file(path, old) == 0) {
            used_journal = true;
            if (rename_file(tmp, path) == 0) committed = true;
            else rename_file(old, path);
        }
        if (!committed) { std::remove(tmp.c_str()); return false; }
    } else
#endif
    if (rename_file(tmp, path) != 0) {
        const int error = errno;
        bool committed = false;
        if (error == EEXIST && status(path) == Status::readable) {
            Status prior = status(old);
            bool ready = prior == Status::missing ||
                (prior == Status::readable && std::remove(old.c_str()) == 0);
            if (ready && rename_file(path, old) == 0) {
                used_journal = true;
                if (rename_file(tmp, path) == 0) committed = true;
                else rename_file(old, path); // If rollback fails, load recovers old.
            }
        }
        if (!committed) { std::remove(tmp.c_str()); return false; }
    }
    if (used_journal || status(old) == Status::readable) std::remove(old.c_str());
    return true;
}
} // namespace instant_state_file
