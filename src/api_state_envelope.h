#pragma once
#define PIJAVA_API_STATE_ENVELOPE 1
#include "suite_identity.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <memory>
#include <new>
#include <vector>

// An identified wrapper around the unchanged J2S5 VM payload. Never selects
// a classpath or mutates the live VM. The caller must transactionally select
// the accepted API set before validating/restoring any saved instruction PC.
// Version 1: raw J2S5 payload after 208-byte header.
// Version 2: 4-byte LE raw J2S5 size + LZ4 block payload after 208-byte header
//            (bytes [0..135] keep identical layout for fast JAR SHA-256 probing).
namespace api_state_envelope {
constexpr size_t limit = 256u * 1024u * 1024u;
constexpr size_t prefix_size = 144, header_size = 208;
struct Record { bool legacy=false; std::string api,jar,payload; };
struct RecordView {
    bool legacy=false;
    uint8_t version=1;
    std::string api,jar;
    const char* payload=nullptr;
    size_t payload_size=0;
    std::string owned_payload;
};

namespace lz4_detail {
inline uint32_t read32_le(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline void append_len(std::string& dst, size_t extra) {
    if (extra >= 255) { dst.append(extra / 255, char(255)); extra %= 255; }
    dst.push_back(char(extra));
}
// Standard raw LZ4 block compressor. Appends compressed bytes to dst.
// Returns false early if output would exceed max_out (caller falls back to v1).
inline bool compress_block(const uint8_t* src, size_t src_len, std::string& dst, size_t max_out) {
    constexpr uint32_t kHashLog = 12;
    constexpr uint32_t kHashSize = 1u << kHashLog;
    constexpr uint32_t kMfLimit = 12;
    constexpr uint32_t kLastLiterals = 5;
    constexpr uint32_t kMaxDist = 65535;
    if (src_len < 16 || src_len > 0x7E000000u) return false;
    const size_t base_size = dst.size();
    const size_t out_limit = base_size + max_out;
    uint32_t table[kHashSize] = {};
    const uint32_t len32 = uint32_t(src_len);
    const uint32_t mflimit = len32 - kMfLimit;
    const uint32_t matchlimit = len32 - kLastLiterals;
    uint32_t ip = 0, anchor = 0;

    auto hash4 = [](uint32_t v) -> uint32_t {
        return (v * 2654435761u) >> (32u - kHashLog);
    };

    for (;;) {
        uint32_t ref = 0;
        uint32_t next_ip = ip;
        uint32_t search_nb = 1u << 6;
        bool found = false;
        while (next_ip < mflimit) {
            ip = next_ip;
            const uint32_t step = search_nb >> 6;
            search_nb += 1;
            next_ip = ip + step;
            const uint32_t v = read32_le(src + ip);
            const uint32_t h = hash4(v);
            const uint32_t ref_plus1 = table[h];
            table[h] = ip + 1;
            if (ref_plus1 != 0) {
                const uint32_t cand = ref_plus1 - 1;
                if (ip > cand && (ip - cand) <= kMaxDist && read32_le(src + cand) == v) {
                    ref = cand;
                    found = true;
                    break;
                }
            }
        }
        if (!found) break;

        while (ip > anchor && ref > 0 && src[ip - 1] == src[ref - 1]) { --ip; --ref; }

        uint32_t match_len = 4;
        while (ip + match_len + 8 <= matchlimit) {
            uint64_t a, b;
            std::memcpy(&a, src + ref + match_len, 8);
            std::memcpy(&b, src + ip + match_len, 8);
            if (a != b) break;
            match_len += 8;
        }
        while (ip + match_len < matchlimit && src[ref + match_len] == src[ip + match_len]) ++match_len;

        const uint32_t lit_len = ip - anchor;
        const uint32_t ml_code = match_len - 4;
        const size_t approx_need = 1 + (lit_len / 255) + 1 + lit_len + 2 + (ml_code / 255) + 1;
        if (dst.size() + approx_need > out_limit) return false;

        const uint8_t token = uint8_t(((lit_len >= 15 ? 15u : lit_len) << 4) | (ml_code >= 15 ? 15u : ml_code));
        dst.push_back(char(token));
        if (lit_len >= 15) append_len(dst, lit_len - 15);
        if (lit_len) dst.append(reinterpret_cast<const char*>(src + anchor), lit_len);
        const uint32_t off = ip - ref;
        dst.push_back(char(off & 0xFFu));
        dst.push_back(char((off >> 8) & 0xFFu));
        if (ml_code >= 15) append_len(dst, ml_code - 15);

        ip += match_len;
        anchor = ip;
        if (ip < mflimit) {
            const uint32_t prev = ip - 2;
            table[hash4(read32_le(src + prev))] = prev + 1;
        } else {
            break;
        }
    }

    const uint32_t last_lit = len32 - anchor;
    const size_t tail_need = 1 + (last_lit >= 15 ? (last_lit - 15) / 255 + 1 : 0) + last_lit;
    if (dst.size() + tail_need > out_limit) return false;
    dst.push_back(char((last_lit >= 15 ? 15u : last_lit) << 4));
    if (last_lit >= 15) append_len(dst, last_lit - 15);
    if (last_lit) dst.append(reinterpret_cast<const char*>(src + anchor), last_lit);
    return dst.size() <= out_limit;
}

inline bool decompress_block(const uint8_t* src, size_t src_len, uint8_t* dst, size_t dst_len) {
    size_t ip = 0, op = 0;
    while (ip < src_len) {
        const uint8_t token = src[ip++];
        size_t lit_len = token >> 4;
        if (lit_len == 15) {
            uint8_t s = 0;
            do {
                if (ip >= src_len) return false;
                s = src[ip++];
                if (lit_len > dst_len - op) return false;
                lit_len += s;
            } while (s == 255);
        }
        if (lit_len > src_len - ip || lit_len > dst_len - op) return false;
        if (lit_len) {
            std::memcpy(dst + op, src + ip, lit_len);
            ip += lit_len;
            op += lit_len;
        }
        if (ip == src_len) break;
        if (src_len - ip < 2) return false;
        const size_t offset = size_t(src[ip]) | (size_t(src[ip + 1]) << 8);
        ip += 2;
        if (offset == 0 || offset > op) return false;
        size_t match_len = size_t(token & 0x0Fu) + 4;
        if ((token & 0x0Fu) == 15) {
            uint8_t s = 0;
            do {
                if (ip >= src_len) return false;
                s = src[ip++];
                if (match_len > dst_len - op) return false;
                match_len += s;
            } while (s == 255);
        }
        if (match_len > dst_len - op) return false;
        const size_t match_pos = op - offset;
        if (offset == 1) {
            std::memset(dst + op, dst[match_pos], match_len);
        } else if (offset >= match_len) {
            std::memcpy(dst + op, dst + match_pos, match_len);
        } else if (match_len >= 64) {
            // LZ4 repeats the offset-byte pattern, not memmove semantics.
            // Start with one full period, then double the initialized prefix.
            // Each source ends at or before its destination, including the tail.
            std::memcpy(dst + op, dst + match_pos, offset);
            for (size_t done = offset; done < match_len;) {
                const size_t n = std::min(done, match_len - done);
                std::memcpy(dst + op + done, dst + op, n);
                done += n;
            }
        } else {
            for (size_t k = 0; k < match_len; ++k) dst[op + k] = dst[match_pos + k];
        }
        op += match_len;
    }
    return op == dst_len && ip == src_len;
}
} // namespace lz4_detail

inline bool fingerprint(const std::string& v) {
    return v.size()==64 && std::all_of(v.begin(),v.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
}
inline std::string digest(const char* prefix,size_t n,const char* payload,size_t bytes) {
    rms_suite_identity_detail::Sha256 sha;
    sha.update(reinterpret_cast<const uint8_t*>(prefix),n);
    sha.update(reinterpret_cast<const uint8_t*>(payload),bytes);
    return sha.finish();
}
inline bool encode_in_place(const std::string& api,const std::string& jar,
                            std::string& buffer,std::string& error) {
    error.clear();
    if(!fingerprint(api)||!fingerprint(jar)){error="identity";return false;}
    if(buffer.size()<header_size+4||buffer.compare(header_size,4,"J2S5")){error="payload_format";return false;}
    const size_t payload_bytes=buffer.size()-header_size;
    if(payload_bytes>limit-header_size){error="size";return false;}
    char* dst=&buffer[0];
    std::memcpy(dst,"J2S6\1\0\0\0",8);
    std::memcpy(dst+8,api.data(),64);
    std::memcpy(dst+72,jar.data(),64);
    const uint64_t size=payload_bytes;
    for(unsigned i=0;i<8;++i)dst[136+i]=char(size>>(8*i));
    const std::string h=digest(dst,prefix_size,dst+header_size,payload_bytes);
    std::memcpy(dst+prefix_size,h.data(),64);
    return true;
}
inline bool encode(const std::string& api,const std::string& jar,const std::string& payload,
                   std::string& out,std::string& error) {
    error.clear();
    if(!fingerprint(api)||!fingerprint(jar)){error="identity";return false;}
    if(payload.size()<4||payload.compare(0,4,"J2S5")){error="payload_format";return false;}
    if(payload.size()>limit-header_size){error="size";return false;}
    std::string result;
    result.reserve(header_size+payload.size());
    result.append("J2S6\1\0\0\0",8);result+=api;result+=jar;
    const uint64_t size=payload.size();for(unsigned i=0;i<8;++i)result.push_back(char(size>>(8*i)));
    result+=digest(result.data(),result.size(),payload.data(),payload.size());
    result+=payload;out.swap(result);return true;
}
namespace lz4_detail {
// Validated payload only. A failed attempt leaves out untouched, so each
// caller can seal the uncompressed bytes exactly once in its own buffer.
inline bool try_frame(const std::string& api,const std::string& jar,const char* payload,
                      size_t payload_bytes,std::string& out) {
    if(payload_bytes>=64){
        std::string comp;
        comp.reserve(header_size + 4 + std::min(payload_bytes / 2 + 1024, payload_bytes));
        comp.resize(header_size + 4, '\0');
        const uint32_t raw32 = uint32_t(payload_bytes);
        comp[header_size + 0] = char(raw32 & 0xFFu);
        comp[header_size + 1] = char((raw32 >> 8) & 0xFFu);
        comp[header_size + 2] = char((raw32 >> 16) & 0xFFu);
        comp[header_size + 3] = char((raw32 >> 24) & 0xFFu);
        const size_t max_comp = payload_bytes - 20;
        if(lz4_detail::compress_block(reinterpret_cast<const uint8_t*>(payload), payload_bytes, comp, max_comp)){
            const size_t body_bytes = comp.size() - header_size;
            char* dst = &comp[0];
            std::memcpy(dst, "J2S6\2\0\0\0", 8);
            std::memcpy(dst + 8, api.data(), 64);
            std::memcpy(dst + 72, jar.data(), 64);
            const uint64_t size = body_bytes;
            for(unsigned i = 0; i < 8; ++i) dst[136 + i] = char(size >> (8 * i));
            const std::string h = digest(dst, prefix_size, dst + header_size, body_bytes);
            std::memcpy(dst + prefix_size, h.data(), 64);
            out.swap(comp);
            return true;
        }
    }
    return false;
}
} // namespace lz4_detail
// Encode as J2S6 v2 (LZ4 block) when it shrinks the payload; otherwise fall back to J2S6 v1.
inline bool encode_v2(const std::string& api,const std::string& jar,const char* payload,size_t payload_bytes,
                      std::string& out,std::string& error) {
    error.clear();
    if(!fingerprint(api)||!fingerprint(jar)){error="identity";return false;}
    if(!payload||payload_bytes<4||std::memcmp(payload,"J2S5",4)!=0){error="payload_format";return false;}
    if(payload_bytes>limit-header_size){error="size";return false;}
    if(lz4_detail::try_frame(api, jar, payload, payload_bytes, out)) return true;
    // Defer swapping in case payload points into out.
    std::string raw;
    raw.reserve(header_size + payload_bytes);
    raw.resize(header_size);
    raw.append(payload, payload_bytes);
    if(!encode_in_place(api, jar, raw, error)) return false;
    out.swap(raw);
    return true;
}
inline bool encode_in_place_v2(const std::string& api,const std::string& jar,
                               std::string& buffer,std::string& error) {
    error.clear();
    if(!fingerprint(api)||!fingerprint(jar)){error="identity";return false;}
    if(buffer.size()<header_size+4||buffer.compare(header_size,4,"J2S5")){error="payload_format";return false;}
    const size_t payload_bytes = buffer.size() - header_size;
    if(payload_bytes>limit-header_size){error="size";return false;}
    if(lz4_detail::try_frame(api, jar, buffer.data() + header_size, payload_bytes, buffer))
        return true;
    return encode_in_place(api, jar, buffer, error);
}
// Optional caller-owned workspace for direct VM parsing. It must outlive out,
// just like in for a borrowed v1 payload. The string-owning API is unchanged.
inline bool decode_view(const std::string& in,const std::vector<std::string>& known,
                        RecordView& out,std::string& error,std::unique_ptr<char[]>* workspace=nullptr) {
    out=RecordView{};error.clear();
    auto reject=[&](const char* reason){error=reason;return false;};
    if(in.size()<4||in.size()>limit)return reject("size");
    if(in.compare(0,4,"J2S5")==0){out.legacy=true;out.version=0;out.payload=in.data();out.payload_size=in.size();return true;}
    if(in.compare(0,4,"J2S6"))return reject("format");
    if(in.size()<header_size)return reject("truncated_header");
    const bool is_v1 = !in.compare(4,4,std::string("\1\0\0\0",4));
    const bool is_v2 = !in.compare(4,4,std::string("\2\0\0\0",4));
    if(!is_v1 && !is_v2)return reject("version");
    const std::string api=in.substr(8,64),jar=in.substr(72,64);
    if(!fingerprint(api)||!fingerprint(jar))return reject("identity");
    if(std::find(known.begin(),known.end(),api)==known.end())return reject("unknown_api");
    uint64_t bytes=0;for(unsigned i=0;i<8;++i)bytes|=uint64_t(uint8_t(in[136+i]))<<(8*i);
    if(bytes<4||bytes>limit-header_size||bytes!=in.size()-header_size)return reject("size");
    if(is_v1 && in.compare(header_size,4,"J2S5"))return reject("payload_format");
    // Includes identity/version/length: modifying an API id or version byte
    // invalidates the SHA-256 before any decompression or payload decoding.
    if(in.substr(prefix_size,64)!=digest(in.data(),prefix_size,in.data()+header_size,size_t(bytes)))
        return reject("payload_hash");
    if(is_v2){
        if(bytes<5)return reject("payload_format");
        const uint8_t* body = reinterpret_cast<const uint8_t*>(in.data() + header_size);
        const uint32_t raw_size = lz4_detail::read32_le(body);
        if(raw_size<4||size_t(raw_size)>limit-header_size)return reject("size");
        std::string raw;
        std::unique_ptr<char[]> scratch;
        if (workspace) {
            // All bytes are initialized by successful decompression. Do not
            // clear the entire output first or abort for a failed scratch alloc.
            scratch.reset(new (std::nothrow) char[raw_size]);
            if (!scratch) return reject("memory");
        } else raw.resize(raw_size);
        char* dst = workspace ? scratch.get() : &raw[0];
        if(!lz4_detail::decompress_block(body + 4, size_t(bytes) - 4,
                                         reinterpret_cast<uint8_t*>(dst), size_t(raw_size)))
            return reject("payload_format");
        if(std::memcmp(dst,"J2S5",4))return reject("payload_format");
        out.version=2;
        out.api=api;out.jar=jar;
        if (workspace) workspace->swap(scratch);
        else out.owned_payload.swap(raw);
        out.payload=workspace ? workspace->get() : out.owned_payload.data();
        out.payload_size=raw_size;
        return true;
    }
    out.version=1;
    out.api=api;out.jar=jar;out.payload=in.data()+header_size;out.payload_size=size_t(bytes);return true;
}
inline bool decode(const std::string& in,const std::vector<std::string>& known,
                   Record& out,std::string& error) {
    out=Record{};
    RecordView view;
    if(!decode_view(in,known,view,error))return false;
    out.legacy=view.legacy;out.api=std::move(view.api);out.jar=std::move(view.jar);
    if(!view.owned_payload.empty()) out.payload.swap(view.owned_payload);
    else out.payload.assign(view.payload,view.payload_size);
    return true;
}
}
