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
        length_ = static_cast<uint32_t>(length);
        width_ = static_cast<uint8_t>(width);
        kind_ = kind;
        ++reference_version_; last_reference_write_=SIZE_MAX;
        layout_version_ = content_version_ = resver::tick(); ++resver::g_stats.array_layout;
        return true;
    }

    std::size_t size() const { return length_; }
    bool empty() const { return length_ == 0; }
    bool references() const { return kind_ == 'R'; }
    uint64_t reference_version() const { return reference_version_; }
    size_t last_reference_write() const { return last_reference_write_; }
    std::size_t payload_bytes() const { return bytes_.size(); }
    std::size_t capacity_bytes() const { return bytes_.capacity(); }

    // Only called by GC after this Java array has been proven unreachable.
    // Reference arrays stay on the ordinary destruction path.
    void recycle_dead_primitive(PrimitiveBufferPool& pool) {
        if(kind_ && kind_!='R')pool.release(bytes_);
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
    uint32_t length_ = 0;
    uint8_t width_ = 0;
    char kind_ = 0;
};

#endif // J2ME_VM_ARRAY_STORAGE_H
