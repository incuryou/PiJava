#pragma once
// Menu details from the JAR manifest and actual file size (display only).
// Reads only META-INF/MANIFEST.MF (central directory + that one entry), never
// the whole archive. Results are cached by path. Save/RMS/speed keys never use it.
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "puff_init.h"
#include "menu_jar.h"
#include "manifest_attributes.h"

extern "C" int puff(unsigned char* dest, unsigned long* destlen, const unsigned char* source, unsigned long* sourcelen);

namespace game_names {

using menu_jar::le16;
using menu_jar::le32;

// Strict UTF-8 decode; returns false on any malformed sequence.
inline bool utf8_codepoints(const std::string& s, std::vector<uint32_t>* out) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        uint32_t cp; size_t n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c & 0xe0) == 0xc0) { cp = c & 0x1f; n = 2; }
        else if ((c & 0xf0) == 0xe0) { cp = c & 0x0f; n = 3; }
        else if ((c & 0xf8) == 0xf0) { cp = c & 0x07; n = 4; }
        else return false;
        if (i + n > s.size()) return false;
        for (size_t k = 1; k < n; ++k) {
            const unsigned char d = (unsigned char)s[i + k];
            if ((d & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (d & 0x3f);
        }
        if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && (cp < 0x10000 || cp > 0x10ffff)) ||
            (cp >= 0xd800 && cp <= 0xdfff)) return false;
        if (out) out->push_back(cp);
        i += n;
    }
    return true;
}
inline bool has_cjk(const std::string& s) {
    std::vector<uint32_t> cps;
    if (!utf8_codepoints(s, &cps)) return false;
    for (uint32_t cp : cps)
        if ((cp >= 0x3400 && cp <= 0x9fff) || (cp >= 0xf900 && cp <= 0xfaff) || (cp >= 0x20000 && cp <= 0x3134f)) return true;
    return false;
}
inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}
// Manifest attributes (BOM, CRLF and 72-byte continuation lines handled).
inline std::map<std::string, std::string> parse_manifest(const std::string& text) {
    std::map<std::string, std::string> props;
    manifest_attributes::read(text,true,[&](const std::string& name,const std::string& value){
        const std::string key=trim(name);
        if(!key.empty())props.emplace(key,trim(value));
    });
    return props;
}
inline std::string strip_jar(const std::string& path) {
    std::string base = path;
    const size_t slash = base.find_last_of('/');
    if (slash != std::string::npos) base = base.substr(slash + 1);
    if (base.size() > 4) {
        std::string ext = base.substr(base.size() - 4);
        for (char& ch : ext) ch = char(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch);
        if (ext == ".jar") base.resize(base.size() - 4);
    }
    return base;
}
// Rule: MIDlet-Name (UTF-8); if it has no CJK but MIDlet-1's first field does, use that;
// empty/invalid -> "" (caller falls back to the file name without .jar).
inline std::string choose_name(const std::map<std::string, std::string>& props) {
    auto get = [&](const char* k) { auto it = props.find(k); return it == props.end() ? std::string() : it->second; };
    std::string name = get("MIDlet-Name");
    if (!utf8_codepoints(name, nullptr)) name.clear();
    std::string m1 = get("MIDlet-1");
    const size_t comma = m1.find(',');
    if (comma != std::string::npos) m1 = m1.substr(0, comma);
    m1 = trim(m1);
    if (!has_cjk(name) && has_cjk(m1)) return m1;
    return name;
}

// Reads only META-INF/MANIFEST.MF. Title parsing retains its historical
// tolerance (including absent CRCs); icon extraction has stricter validation.
// size_bytes is populated even for an invalid ZIP; -1 means unavailable.
inline menu_metadata::ManifestResult read_manifest_typed(const std::string& path, uint64_t* size_bytes = nullptr) {
    using menu_metadata::ReadState;
    menu_metadata::ManifestResult result;
    result.state=ReadState::Invalid;
    if (size_bytes) *size_bytes=uint64_t(-1);
    menu_metadata::detail::File file(path);
    if (!file.handle) { result.state=ReadState::IoError; result.os_error=file.os_error; return result; }
    std::vector<uint8_t> central, comp;
    uint8_t local[30];
    do {
        if (!file.seek(0, SEEK_END)) break;
        const long size=file.tell();
        if (size>=0 && size_bytes) *size_bytes=uint64_t(size);
        menu_jar::EndRecord end_record;
        if (!menu_jar::find_end(file,size,menu_jar::EndCheck::Signature,end_record)) {
            if (menu_jar::read_local_member(file,size,"META-INF/MANIFEST.MF",1u<<20,true,comp)) {
                result.text.assign(reinterpret_cast<const char*>(comp.data()),comp.size());
                result.state=ReadState::Ready;
            }
            break;
        }
        const auto* end=end_record.bytes.data();
        const uint32_t cd_size=le32(end+12), cd_off=le32(end+16);
        if (cd_off==0xffffffffu || uint64_t(cd_off)+cd_size>uint64_t(size) || cd_size>(16u<<20)) break;
        central.resize(cd_size);
        if (!file.seek(long(cd_off), SEEK_SET) || !file.read(central.data(), central.size())) break;
        size_t pos=0; bool found=false, invalid=false; uint32_t method=0, csize=0, usize=0, lofs=0, records=0;
        while (pos<central.size()) {
            if (central.size()-pos<46 || le32(&central[pos])!=0x02014b50u) { invalid=true; break; }
            const size_t nlen=le16(&central[pos+28]), elen=le16(&central[pos+30]), clen=le16(&central[pos+32]);
            const size_t length=46+nlen+elen+clen;
            if (length>central.size()-pos) { invalid=true; break; }
            ++records;
            constexpr char manifest[]="META-INF/MANIFEST.MF";
            if (nlen==sizeof(manifest)-1 &&
                std::equal(manifest,manifest+nlen,central.data()+pos+46,[](char expected,uint8_t value) {
                    if (value>='a' && value<='z') value-=32;
                    return value==expected;
                })) {
                if (le16(&central[pos+8])&1) { invalid=true; break; }
                method=le16(&central[pos+10]); csize=le32(&central[pos+20]);
                usize=le32(&central[pos+24]); lofs=le32(&central[pos+42]);
                found=true; break;
            }
            pos+=length;
        }
        if (invalid) break;
        if (!found) {
            // A negative is permanent only after a complete, valid directory.
            if (records!=le16(end+10) || le16(end+4) || le16(end+6) ||
                le16(end+8)!=le16(end+10) || uint64_t(cd_off)+cd_size>uint64_t(end_record.offset)) break;
            result.state=ReadState::Absent; break;
        }
        if (usize>(1u<<20) || csize>(1u<<20) || uint64_t(lofs)+30>uint64_t(size)) break;
        if (!file.seek(long(lofs), SEEK_SET) || !file.read(local, sizeof(local)) || le32(local)!=0x04034b50u) break;
        const uint64_t data=uint64_t(lofs)+30+le16(&local[26])+le16(&local[28]);
        if (data+csize>uint64_t(size)) break;
        comp.resize(csize?csize:1);
        if (!file.seek(long(data), SEEK_SET) || !file.read(comp.data(), csize)) break;
        if (method==0) { result.text.assign((const char*)comp.data(), csize); result.state=ReadState::Ready; }
        else if (method==8) {
            std::vector<uint8_t> raw(usize?usize:1);
            unsigned long dlen=raw.size(), slen=csize;
            if (j2me_image::inflate_raw(raw.data(), &dlen, comp.data(), &slen)!=0) break;
            result.text.assign((const char*)raw.data(), dlen); result.state=ReadState::Ready;
        }
    } while (false);
    file.close();
    if (file.os_error) { result.state=ReadState::IoError; result.os_error=file.os_error; result.text.clear(); }
    return result;
}
// Compatibility API: do not overwrite out on an unsuccessful read.
inline bool read_manifest_only(const std::string& path, std::string& out, uint64_t* size_bytes = nullptr) {
    auto result=read_manifest_typed(path,size_bytes);
    if (result.state!=menu_metadata::ReadState::Ready) return false;
    out=std::move(result.text); return true;
}

struct Cache {
    std::map<std::string, std::string> names, details;
    int reads = 0, hits = 0, misses = 0;
    // Display name for the menu detail line; file name without .jar if none.
    const std::string& get(const std::string& path) {
        auto it = names.find(path);
        if (it != names.end()) { ++hits; return it->second; }
        ++reads;
        std::string text, name, version;
        uint64_t bytes;
        if (read_manifest_only(path, text, &bytes)) {
            const auto props = parse_manifest(text);
            name = choose_name(props);
            const auto found = props.find("MIDlet-Version");
            if (found != props.end() && utf8_codepoints(found->second, nullptr)) version = found->second;
        }
        if (name.empty()) { name = strip_jar(path); ++misses; }
        details[path] = name + " · " + (version.empty() ? "版本未知" : "版本 " + version) + " · " +
            (bytes == uint64_t(-1) ? "大小未知" : std::to_string(bytes / 1024 + (bytes % 1024 != 0)) + " KB");
        return names[path] = name;
    }
    const std::string& get_detail(const std::string& path) {
        get(path);
        return details.find(path)->second;
    }
};

}  // namespace game_names
