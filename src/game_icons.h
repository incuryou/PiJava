#pragma once
#include "game_icon_pixels.h"
#include "game_names.h"
#include "native_image_jobs.h"
#include <cstring>

namespace game_icons {
constexpr size_t max_entry=256*1024, max_directory=2*1024*1024;
constexpr unsigned max_dimension=256;
using menu_jar::crc32;
// Bounded, read-only ZIP member extraction. Never uses VM resources or ZIP cache.
struct EntryResult { menu_metadata::ReadState state=menu_metadata::ReadState::Invalid; int os_error=0; };
namespace detail {
using menu_metadata::ReadState;
using menu_jar::le16;
using menu_jar::le32;

inline bool safe_relative_path(std::string_view path) {
    if (path.empty() || path.size() > 1024 || path.find('\0') != path.npos || path.find('\\') != path.npos)
        return false;
    for (;;) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == path.npos) return true;
        path.remove_prefix(slash + 1);
    }
}

class Archive {
    menu_metadata::detail::File file_;
    long size_ = 0;
    uint32_t offset_ = 0, records_ = 0;
    std::vector<uint8_t> directory_;
    bool loaded_ = false, missing_end_ = false;
    enum class Match { Exact, Folded, Basename };

    bool read_member(size_t position, size_t cap, std::vector<uint8_t>& out) {
        const auto* found = directory_.data() + position;
        const std::string_view member(reinterpret_cast<const char*>(found + 46), le16(found + 28));
        const uint32_t method = le16(found + 10), crc = le32(found + 16);
        const uint32_t csize = le32(found + 20), usize = le32(found + 24), local = le32(found + 42);
        if (usize > cap || csize > cap || (method != 0 && method != 8) || uint64_t(local) + 30 > offset_)
            return false;
        uint8_t header[30];
        if (!file_.seek(long(local), SEEK_SET) || !file_.read(header, sizeof(header)) ||
            le32(header) != 0x04034b50u || (le16(header + 6) & 1) || le16(header + 8) != method)
            return false;
        const uint32_t names = le16(header + 26), extra = le16(header + 28);
        const uint64_t data = uint64_t(local) + sizeof(header) + names + extra;
        if (data + csize > offset_ || names != member.size()) return false;
        std::string local_name(names, '\0');
        if (!file_.read(local_name.data(), names) || local_name != member) return false;
        return (!extra || file_.seek(long(data), SEEK_SET)) &&
               menu_jar::read_payload(file_, method, csize, usize, crc, out);
    }

public:
    explicit Archive(const std::string& path) : file_(path) {
        if (!file_.handle || !file_.seek(0, SEEK_END)) return;
        size_ = file_.tell();
        menu_jar::EndRecord end;
        bool has_signature = false;
        if (!menu_jar::find_end(file_, size_, menu_jar::EndCheck::ExactComment, end, &has_signature)) {
            missing_end_ = !has_signature && !file_.os_error;
            return;
        }
        const auto* record = end.bytes.data();
        const uint32_t bytes = le32(record + 12);
        offset_ = le32(record + 16);
        records_ = le16(record + 10);
        if (le16(record + 4) || le16(record + 6) || records_ != le16(record + 8) ||
            records_ > 8192 || bytes > max_directory || uint64_t(offset_) + bytes > uint64_t(end.offset)) return;
        directory_.resize(bytes);
        loaded_ = file_.seek(long(offset_), SEEK_SET) && file_.read(directory_.data(), directory_.size());
    }

    ReadState extract(std::string_view wanted, std::vector<uint8_t>& out, size_t cap,
                      Match match = Match::Exact, bool identical_manifests = false) {
        if (!loaded_) return ReadState::Invalid;
        std::array<size_t, menu_jar::max_equivalent_members> matches;
        size_t found = 0;
        size_t pos = 0;
        for (uint32_t n = 0; n < records_; ++n) {
            if (directory_.size() - pos < 46) return ReadState::Invalid;
            const auto* h = directory_.data() + pos;
            if (le32(h) != 0x02014b50u) return ReadState::Invalid;
            const size_t names = le16(h + 28);
            const size_t length = 46 + names + le16(h + 30) + le16(h + 32);
            if (length > directory_.size() - pos) return ReadState::Invalid;
            const std::string_view member(reinterpret_cast<const char*>(h + 46), names);
            auto name = member;
            if (match == Match::Basename) {
                const auto slash = name.find_last_of('/');
                if (slash != name.npos) name.remove_prefix(slash + 1);
            }
            const bool equal = match == Match::Exact ? name == wanted : menu_jar::ascii_equal(name, wanted);
            if (equal) {
                if ((found && !identical_manifests) || found == matches.size() ||
                    (le16(h + 8) & 1) || le16(h + 34) ||
                    (match != Match::Exact && !safe_relative_path(member)))
                    return ReadState::Invalid;
                matches[found++] = pos;
            }
            pos += length;
        }
        if (pos != directory_.size()) return ReadState::Invalid;
        if (found == 0) return ReadState::Absent;
        if (!read_member(matches[0], cap, out)) return ReadState::Invalid;
        for (size_t i = 1; i < found; ++i) {
            std::vector<uint8_t> other;
            if (!read_member(matches[i], cap, other) || other != out) return ReadState::Invalid;
        }
        return ReadState::Ready;
    }

    ReadState manifest(std::vector<uint8_t>& out) {
        constexpr std::string_view name = "META-INF/MANIFEST.MF";
        constexpr size_t cap = 64 * 1024;
        if (missing_end_)
            return menu_jar::read_local_member(file_, size_, name, cap, true, out) ? ReadState::Ready : ReadState::Invalid;
        const auto state = extract(name, out, cap, Match::Exact, true);
        return state == ReadState::Absent ? extract(name, out, cap, Match::Folded, true) : state;
    }

    ReadState exact_icon(std::string_view name, std::vector<uint8_t>& out) {
        if (missing_end_)
            return menu_jar::read_local_member(file_, size_, name, max_entry, false, out) ? ReadState::Ready : ReadState::Invalid;
        return extract(name, out, max_entry);
    }

    ReadState related_icon(std::string_view name, std::vector<uint8_t>& out) {
        const auto state = extract(name, out, max_entry, Match::Folded);
        if (state != ReadState::Absent) return state;
        const auto slash = name.find_last_of('/');
        return extract(slash == name.npos ? name : name.substr(slash + 1), out, max_entry, Match::Basename);
    }

    EntryResult finish(ReadState state, std::vector<uint8_t>& out) {
        file_.close();
        if (file_.os_error) state = ReadState::IoError;
        if (state != ReadState::Ready) out.clear();
        return {state, file_.os_error};
    }
};
}
inline EntryResult entry_typed(const std::string& path,const std::string& wanted,std::vector<uint8_t>& out,size_t cap=max_entry){
    detail::Archive archive(path);
    return archive.finish(archive.extract(wanted,out,cap),out);
}
inline bool entry(const std::string& path,const std::string& wanted,std::vector<uint8_t>& out,size_t cap=max_entry){
    return entry_typed(path,wanted,out,cap).state==menu_metadata::ReadState::Ready;
}
inline std::string icon_declaration(const std::map<std::string,std::string>& props){
    std::string name;auto m=props.find("MIDlet-1");if(m!=props.end()){auto comma=m->second.find(',');if(comma!=std::string::npos){auto next=m->second.find(',',comma+1);if(next!=std::string::npos)name=game_names::trim(m->second.substr(comma+1,next-comma-1));}}
    if(name.empty()){auto i=props.find("MIDlet-Icon");if(i!=props.end())name=game_names::trim(i->second);}
    return name;
}
inline std::string normalized_icon_path(std::string name) {
    std::replace(name.begin(), name.end(), '\\', '/');
    const auto first = name.find_first_not_of('/');
    if (first == name.npos) return {};
    name.erase(0, first);
    return detail::safe_relative_path(name) ? name : std::string{};
}
// The general game decoder intentionally has tolerant fallback behavior.
// Launcher icons require a valid zlib checksum too; never change VM PNG semantics.
// One extra bounded inflate occurs only on a cold worker job, not cache hits.
inline bool valid_zlib(const std::vector<uint8_t>& encoded,size_t raw_limit){
    if(encoded.size()<6||(encoded[0]&15)!=8||(encoded[0]>>4)>7||
        ((unsigned(encoded[0])<<8)|encoded[1])%31||(encoded[1]&32))return false;
    std::vector<uint8_t> raw(raw_limit);unsigned long size=raw.size(),input=encoded.size()-6;
    if(j2me_image::inflate_raw(raw.data(),&size,encoded.data()+2,&input)||input!=encoded.size()-6)return false;
    uint32_t a=1,b=0;
    for(size_t pos=0;pos<size;){const size_t end=std::min(size_t(size),pos+5552);while(pos<end){a+=raw[pos++];b+=a;}a%=65521;b%=65521;}
    return ((b<<16)|a)==native_image::read_be32(encoded.data()+encoded.size()-4);
}
inline size_t verified_png_length(const std::vector<uint8_t>& png){
    static const uint8_t signature[]={137,80,78,71,13,10,26,10};
    if(png.size()<33||std::memcmp(png.data(),signature,8))return 0;
    bool header=false,data=false,palette=false,transparency=false;
    std::vector<uint8_t> encoded;size_t raw_limit=0;
    for(size_t p=8;p+12<=png.size();){
        uint32_t n=native_image::read_be32(png.data()+p);if(n>png.size()-p-12)return 0;
        const auto* type=png.data()+p+4;const auto* body=type+4;
        if(crc32(type,size_t(n)+4)!=native_image::read_be32(body+n))return 0;
        if(!std::memcmp(type,"IHDR",4)){
            if(header||p!=8||n!=13)return 0;header=true;
            const auto w=native_image::read_be32(body),h=native_image::read_be32(body+4);if(!w||!h||w>max_dimension||h>max_dimension)return 0;
            // RGBA8 pixels plus a conservative Adam7 scanline-filter allowance.
            raw_limit=(size_t(w)*4+8)*h;
        }else if(!header)return 0;
        else if(!std::memcmp(type,"IDAT",4)){data=true;encoded.insert(encoded.end(),body,body+n);}
        else if(!std::memcmp(type,"PLTE",4)){if(palette||data||!n||n>768||n%3)return 0;palette=true;}
        else if(!std::memcmp(type,"tRNS",4)){if(transparency||data)return 0;transparency=true;}
        // Some JARs attach data after IEND. Only the verified PNG goes to the decoder.
        else if(!std::memcmp(type,"IEND",4))
            return n==0&&data&&(png[25]!=3||palette)&&valid_zlib(encoded,raw_limit) ? p+12 : 0;
        else if(!(type[0]&32))return 0;
        p+=size_t(n)+12;
    }
    return 0;
}
inline menu_metadata::ReadState extract_icon(detail::Archive& archive,std::vector<uint8_t>& png){
    using menu_metadata::ReadState;
    std::vector<uint8_t> manifest;
    auto state=archive.manifest(manifest);
    if(state!=ReadState::Ready)return state;
    const auto props=game_names::parse_manifest(std::string(manifest.begin(),manifest.end()));
    const auto declared = icon_declaration(props);
    if (declared.empty()) return ReadState::Absent;
    const auto name = normalized_icon_path(declared);
    state = name.empty() ? ReadState::Invalid : archive.exact_icon(name, png);
    if (state == ReadState::Ready) return state;
    std::string other;
    auto other_state = ReadState::Absent;
    const auto fallback = props.find("MIDlet-Icon");
    if (fallback != props.end()) {
        other = normalized_icon_path(game_names::trim(fallback->second));
        if (!other.empty() && other != name) {
            other_state = archive.exact_icon(other, png);
            if (other_state == ReadState::Ready) return other_state;
        } else other.clear();
    }
    if (state == ReadState::Absent) state = archive.related_icon(name, png);
    if (state == ReadState::Ready) return state;
    if (!other.empty() && other_state == ReadState::Absent) {
        other_state = archive.related_icon(other, png);
        if (other_state == ReadState::Ready) return other_state;
    }
    return other_state == ReadState::Invalid ? other_state : state;
}
inline menu_metadata::IconResult read_typed(const std::string& path){
    using menu_metadata::ReadState;
    std::vector<uint8_t> png;
    {
        // Both members come from the same open JAR and bounded directory.
        // Release the directory and check fclose before decoding pixels.
        detail::Archive archive(path);
        auto image=archive.finish(extract_icon(archive,png),png);
        if(image.state!=ReadState::Ready)return {image.state,{},image.os_error};
    }
    std::vector<uint8_t> rgb,alpha;int w=0,h=0;std::string error;native_image::Diagnostics diagnostics;
    if (const auto length = verified_png_length(png)) {
        png.resize(length);
        if (!native_image::decode_png(png, rgb, alpha, w, h, error, diagnostics)) return {ReadState::Invalid,{},0};
    } else {
        const bool gif = png.size() >= 6 && (!std::memcmp(png.data(), "GIF87a", 6) || !std::memcmp(png.data(), "GIF89a", 6));
        const bool jpeg = png.size() >= 2 && png[0] == 0xff && png[1] == 0xd8;
        if ((!gif && !jpeg) || !native_image::reservation_bytes(png, 1, max_dimension))
            return {ReadState::Invalid,{},0};
        const bool decoded = gif ? native_image::decode_gif(png, rgb, alpha, w, h, error, /* require_complete */ true)
                                 : j2me_image::decode_jpeg(png, rgb, alpha, w, h, error);
        if (!decoded) return {ReadState::Invalid,{},0};
    }
    if (w <= 0 || h <= 0 || unsigned(w) > max_dimension || unsigned(h) > max_dimension)
        return {ReadState::Invalid,{},0};
    auto result=std::make_shared<Icon>();const int dw=w>=h?side:std::max(1,w*side/h),dh=h>=w?side:std::max(1,h*side/w);
    const int left=(side-dw)/2,top=(side-dh)/2;
    for(int y=0;y<dh;++y)for(int x=0;x<dw;++x){const size_t source=size_t(y*h/dh)*w+x*w/dw;result->pixels[size_t(y+top)*side+x+left]=uint32_t(rgb[source*3])|(uint32_t(rgb[source*3+1])<<8)|(uint32_t(rgb[source*3+2])<<16)|(uint32_t(alpha[source])<<24);}
    return {ReadState::Ready,result,0};
}
inline Ptr read(const std::string& path){return read_typed(path).pixels;}
}
