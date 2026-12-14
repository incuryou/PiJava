#ifndef J2ME_VM_ARRAY_STORAGE_H
#define J2ME_VM_ARRAY_STORAGE_H

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
#include "array_descriptor.h"
#include "resource_version.h"
#include "primitive_buffer_pool.h"

// The including translation unit must define Value before including this file.
// Each Java element occupies only its JVM storage width. Floating-point values
// use Value's integer fields, preserving their raw bits without conversion.
class ArrayStorage {
public:
    bool reset(const std::string& descriptor, std::size_t length, PrimitiveBufferPool* pool=nullptr) {
        char kind = 0;
        std::size_t width = 0;
        if (!array_descriptor::parse(descriptor, kind, width) ||
            length > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()) ||
            length > std::numeric_limits<std::size_t>::max() / width ||
            length > bytes_.max_size() / width) {
            return false;
        }
        // Invalid requests leave the old contents intact. As with std::vector
        // elsewhere in the VM, allocation failure is fatal with -fno-exceptions.
        std::vector<uint8_t> replacement;
        const size_t bytes=length*width;
        if(pool && kind!='R' && bytes<=PrimitiveBufferPool::MaxBuffer)pool->acquire(replacement,bytes);
        replacement.resize(bytes,uint8_t{0});
        bytes_.swap(replacement);
        fast_data_ = bytes_.data();
        length_ = static_cast<uint32_t>(length);
        width_ = static_cast<uint8_t>(width);
        kind_ = kind;
        ++reference_version_; last_reference_write_=SIZE_MAX;
        layout_version_ = content_version_ = resver::tick(); ++resver::g_stats.array_layout;
        return true;
    }

    ArrayStorage() = default;
    ArrayStorage(const ArrayStorage& other)
        : reference_version_(other.reference_version_),
          layout_version_(other.layout_version_),
          content_version_(other.content_version_),
          last_reference_write_(other.last_reference_write_),
          bytes_(other.bytes_),
          fast_data_(bytes_.data()),
          length_(other.length_),
          width_(other.width_),
          kind_(other.kind_) {}
    ArrayStorage& operator=(const ArrayStorage& other) {
        if (this != &other) {
            reference_version_ = other.reference_version_;
            layout_version_ = other.layout_version_;
            content_version_ = other.content_version_;
            last_reference_write_ = other.last_reference_write_;
            bytes_ = other.bytes_;
            fast_data_ = bytes_.data();
            length_ = other.length_;
            width_ = other.width_;
            kind_ = other.kind_;
        }
        return *this;
    }
    ArrayStorage(ArrayStorage&& other) noexcept
        : reference_version_(other.reference_version_),
          layout_version_(other.layout_version_),
          content_version_(other.content_version_),
          last_reference_write_(other.last_reference_write_),
          bytes_(std::move(other.bytes_)),
          fast_data_(bytes_.data()),
          length_(other.length_),
          width_(other.width_),
          kind_(other.kind_) {
        other.fast_data_ = nullptr;
        other.length_ = 0;
    }
    ArrayStorage& operator=(ArrayStorage&& other) noexcept {
        if (this != &other) {
            reference_version_ = other.reference_version_;
            layout_version_ = other.layout_version_;
            content_version_ = other.content_version_;
            last_reference_write_ = other.last_reference_write_;
            bytes_ = std::move(other.bytes_);
            fast_data_ = bytes_.data();
            length_ = other.length_;
            width_ = other.width_;
            kind_ = other.kind_;
            other.fast_data_ = nullptr;
            other.length_ = 0;
        }
        return *this;
    }

    std::size_t size() const { return length_; }
    bool empty() const { return length_ == 0; }
    char kind() const { return kind_; }
    uint8_t* fast_data() { return fast_data_; }
    const uint8_t* fast_data() const { return fast_data_; }
    uint64_t* content_version_ptr() { return &content_version_; }
    const uint64_t* reference_version_ptr() const { return &reference_version_; }
    const size_t* last_reference_write_ptr() const { return &last_reference_write_; }
    const uint8_t* const* fast_data_ptr() const { return &fast_data_; }
    const uint32_t* length_ptr() const { return &length_; }
    const char* kind_ptr() const { return &kind_; }
    bool references() const { return kind_ == 'R'; }
    uint64_t reference_version() const { return reference_version_; }
    size_t last_reference_write() const { return last_reference_write_; }
    std::size_t payload_bytes() const { return bytes_.size(); }
    std::size_t capacity_bytes() const { return bytes_.capacity(); }

    // Only called by GC after this Java array has been proven unreachable.
    // Reference arrays stay on the ordinary destruction path.
    void recycle_dead_primitive(PrimitiveBufferPool& pool) {
        if(kind_ && kind_!='R') { pool.release(bytes_); fast_data_ = bytes_.data(); }
    }

    int32_t get_int_fast(std::size_t index) const {
        assert(index < length_ && (kind_ == 'I' || kind_ == 'F'));
        return load<int32_t>(fast_data_ + index * 4);
    }
    int32_t get_ref_fast(std::size_t index) const {
        assert(index < length_ && kind_ == 'R');
        return load<int32_t>(fast_data_ + index * 4);
    }
    int32_t get_short_fast(std::size_t index) const {
        assert(index < length_ && kind_ == 'S');
        const int32_t bits = load<uint16_t>(fast_data_ + index * 2);
        return bits < 32768 ? bits : bits - 65536;
    }
    int32_t get_char_fast(std::size_t index) const {
        assert(index < length_ && kind_ == 'C');
        return load<uint16_t>(fast_data_ + index * 2);
    }
    int32_t get_byte_fast(std::size_t index) const {
        assert(index < length_ && (kind_ == 'B' || kind_ == 'Z'));
        if (kind_ == 'Z') return fast_data_[index] & 1u;
        const int32_t bits = fast_data_[index];
        return bits < 128 ? bits : bits - 256;
    }
    void set_int_fast(std::size_t index, int32_t value) {
        assert(index < length_ && (kind_ == 'I' || kind_ == 'F'));
        content_version_ = resver::tick(); ++resver::g_stats.array_content;
        store(fast_data_ + index * 4, value);
    }
    void set_short_fast(std::size_t index, int32_t value) {
        assert(index < length_ && (kind_ == 'S' || kind_ == 'C'));
        content_version_ = resver::tick(); ++resver::g_stats.array_content;
        store(fast_data_ + index * 2, static_cast<uint16_t>(value));
    }
    void set_byte_fast(std::size_t index, int32_t value) {
        assert(index < length_ && (kind_ == 'B' || kind_ == 'Z'));
        content_version_ = resver::tick(); ++resver::g_stats.array_content;
        fast_data_[index] = kind_ == 'Z' ? (static_cast<uint8_t>(value) & 1u) : static_cast<uint8_t>(value);
    }
    void set_ref_fast(std::size_t index, int32_t ref) {
        assert(index < length_ && kind_ == 'R');
        content_version_ = resver::tick(); ++resver::g_stats.array_content;
        store(fast_data_ + index * 4, ref);
        ++reference_version_; last_reference_write_ = index;
    }

    Value get(std::size_t index) const {
        assert(index < length_);
        const uint8_t* element = bytes_.data() + index * width_;
        switch (kind_) {
        case 'Z': return Value::of_i(element[0] & 1u);
        case 'B': {
            const int32_t bits = element[0];
            return Value::of_i(bits < 128 ? bits : bits - 256);
        }
        case 'C': return Value::of_i(load<uint16_t>(element));
        case 'S': {
            const int32_t bits = load<uint16_t>(element);
            return Value::of_i(bits < 32768 ? bits : bits - 65536);
        }
        case 'I':
        case 'F': return Value::of_i(load<int32_t>(element));
        case 'J':
        case 'D': return Value::of_l(load<int64_t>(element));
        case 'R': return Value::of_ref(load<int32_t>(element));
        default: assert(false); return Value::of_i(0);
        }
    }

    void set(std::size_t index, Value value) {
        assert(index < length_);
        content_version_ = resver::tick(); ++resver::g_stats.array_content; // P2.5 dirty barrier
        uint8_t* element = bytes_.data() + index * width_;
        switch (kind_) {
        case 'Z': element[0] = static_cast<uint8_t>(value.i) & 1u; break;
        case 'B': element[0] = static_cast<uint8_t>(value.i); break;
        case 'C':
        case 'S': store(element, static_cast<uint16_t>(value.i)); break;
        case 'I':
        case 'F': store(element, value.i); break;
        case 'J':
        case 'D': store(element, value.l); break;
        case 'R': { const int32_t ref=value.ref; store(element, ref); ++reference_version_; last_reference_write_=index; break; }
        default: assert(false); break;
        }
    }

    // The caller performs Java reference assignability checks. Reference array
    // descriptors share the same storage kind; primitive kinds must match.
    bool copy_from(const ArrayStorage& source, std::size_t source_index,
                   std::size_t destination_index, std::size_t count) {
        if (kind_ == 0 || kind_ != source.kind_ ||
            source_index > source.length_ || destination_index > length_ ||
            count > source.length_ - source_index ||
            count > length_ - destination_index) {
            return false;
        }
        if (count != 0) {
            std::memmove(bytes_.data() + destination_index * width_,
                         source.bytes_.data() + source_index * width_,
                         count * width_);
            content_version_ = resver::tick(); ++resver::g_stats.array_content; // P2.5 dirty barrier
            if(references()){++reference_version_;last_reference_write_=SIZE_MAX;}
        }
        return true;
    }

    const uint8_t* byte_data() const {
        return kind_ == 'B' || kind_ == 'Z' ? bytes_.data() : nullptr;
    }
    // P2.5: the mutable byte view IS a write barrier (short borrow: write immediately, keep nothing).
    // Read-only callers use the const overload / read_bytes().
    uint8_t* byte_data() {
        if (kind_ != 'B' && kind_ != 'Z') return nullptr;
        content_version_ = resver::tick(); ++resver::g_stats.array_view;
        return bytes_.data();
    }
    const uint8_t* read_bytes() const { return byte_data(); }
    uint64_t layout_version() const { return layout_version_; }
    uint64_t content_version() const { return content_version_; }
    // Raw payload for verification hashing only (read-only).
    const uint8_t* raw_payload() const { return bytes_.data(); }
    // Export packed little-endian J2S5 array bytes directly into dst (size == payload_bytes()).
    void copy_to_little_endian(uint8_t* dst) const {
        const size_t n = bytes_.size();
        if (!n) return;
        if (kind_ == 'Z') {
            const uint8_t* src = bytes_.data();
            for (size_t i = 0; i < n; ++i) dst[i] = src[i] & 1u;
            return;
        }
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
        std::memcpy(dst, bytes_.data(), n);
#else
        const size_t w = width_;
        for (size_t i = 0; i < length_; ++i) {
            const Value v = get(i);
            const uint64_t bits = kind_ == 'R' ? uint32_t(v.ref) : w == 8 ? uint64_t(v.l) : uint32_t(v.i);
            for (size_t k = 0; k < w; ++k) dst[i * w + k] = uint8_t(bits >> (8 * k));
        }
#endif
    }
    // Append straight into the owned J2S5 output on matching hosts; avoid
    // zero-filling the span first. Booleans still require normalization.
    void append_to_little_endian(std::string& dst) const {
        if (bytes_.empty()) return;
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
        if (kind_ != 'Z') {
            dst.append(reinterpret_cast<const char*>(bytes_.data()), bytes_.size());
            return;
        }
#endif
        const size_t off = dst.size();
        dst.resize(off + bytes_.size());
        copy_to_little_endian(reinterpret_cast<uint8_t*>(&dst[off]));
    }
    // Import packed little-endian J2S5 array bytes directly (caller already called reset()).
    bool load_from_little_endian(const uint8_t* src, size_t nbytes) {
        if (nbytes != bytes_.size()) return false;
        if (!nbytes) return true;
        if (kind_ == 'Z') {
            uint8_t* dst = bytes_.data();
            for (size_t i = 0; i < nbytes; ++i) dst[i] = src[i] & 1u;
        } else {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
            std::memcpy(bytes_.data(), src, nbytes);
#else
            const size_t w = width_;
            for (size_t i = 0; i < length_; ++i) {
                uint64_t bits = 0;
                for (size_t k = 0; k < w; ++k) bits |= uint64_t(src[i * w + k]) << (8 * k);
                if (kind_ == 'R') set(i, Value::of_ref(int32_t(bits)));
                else if (w == 8) set(i, Value::of_l(int64_t(bits)));
                else set(i, Value::of_i(int32_t(bits)));
            }
            return true;
#endif
        }
        content_version_ = resver::tick(); ++resver::g_stats.array_content;
        if (kind_ == 'R') { ++reference_version_; last_reference_write_ = SIZE_MAX; }
        return true;
    }
    const int32_t* int_data() const {
        return reinterpret_cast<const int32_t*>(int_bytes_for_read());
    }
    // Short-lived typed read for an owned native copy; never retain across
    // Java allocation/re-entry or hand the borrowed address to a worker.
    const uint8_t* short_bytes_for_read() const {
        return kind_ == 'S' ? bytes_.data() : nullptr;
    }
    const uint8_t* int_bytes_for_read() const {
        return kind_ == 'I' ? bytes_.data() : nullptr;
    }
    const uint8_t* float_bytes_for_read() const {
        return kind_ == 'F' ? bytes_.data() : nullptr;
    }
    const uint8_t* ref_bytes_for_read() const {
        return kind_ == 'R' ? bytes_.data() : nullptr;
    }
    // Synchronous primitive bulk write. The caller validates the complete range
    // before borrowing; no pointer may survive Java allocation or re-entry.
    uint8_t* short_bytes_for_write() {
        if(kind_!='S')return nullptr;
        content_version_=resver::tick();++resver::g_stats.array_view;
        return bytes_.data();
    }
    uint8_t* int_bytes_for_write() {
        if(kind_!='I')return nullptr;
        content_version_=resver::tick();++resver::g_stats.array_view;
        return bytes_.data();
    }
    uint8_t* float_bytes_for_write() {
        if(kind_!='F')return nullptr;
        content_version_=resver::tick();++resver::g_stats.array_view;
        return bytes_.data();
    }
    static inline uint32_t load_u32(const uint8_t* p, std::size_t i) { return load<uint32_t>(p + i * 4); }
    static inline int32_t  load_i32(const uint8_t* p, std::size_t i) { return load<int32_t>(p + i * 4); }
    static inline float    load_f32(const uint8_t* p, std::size_t i) { return load<float>(p + i * 4); }
    static inline int16_t  load_i16(const uint8_t* p, std::size_t i) { return load<int16_t>(p + i * 2); }
    static inline int8_t   load_i8(const uint8_t* p, std::size_t i)  { return static_cast<int8_t>(p[i]); }
    static inline void store_u32(uint8_t* p, std::size_t i, uint32_t v) { store(p + i * 4, v); }
    static inline void store_i32(uint8_t* p, std::size_t i, int32_t v)  { store(p + i * 4, v); }
    static inline void store_f32(uint8_t* p, std::size_t i, float v)    { store(p + i * 4, v); }
    static inline void store_i16(uint8_t* p, std::size_t i, int16_t v)  { store(p + i * 2, v); }
    static inline void store_i8(uint8_t* p, std::size_t i, int8_t v)    { p[i] = static_cast<uint8_t>(v); }

private:
    uint64_t reference_version_ = 0;
    uint64_t layout_version_ = 0, content_version_ = 0;
    size_t last_reference_write_ = SIZE_MAX;
    template <typename T>
    static T load(const uint8_t* source) {
        T result;
        std::memcpy(&result, source, sizeof(result));
        return result;
    }

    template <typename T>
    static void store(uint8_t* destination, T value) {
        std::memcpy(destination, &value, sizeof(value));
    }

    std::vector<uint8_t> bytes_;
    uint8_t* fast_data_ = nullptr;
    uint32_t length_ = 0;
    uint8_t width_ = 0;
    char kind_ = 0;
};

#endif // J2ME_VM_ARRAY_STORAGE_H
