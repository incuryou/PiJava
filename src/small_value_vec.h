#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <type_traits>
#include <utility>

// Inline Small-Buffer-Optimized vector for trivially copyable Value slots.
// Avoids heap malloc/free on Switch newlib for >99% of Java frame locals/stacks
// while remaining drop-in compatible with std::vector<Value> and -fno-exceptions.
template<class T, size_t InlineCap = 16>
class SmallValueVec {
    static_assert(InlineCap > 0, "InlineCap must be positive");
    static_assert(std::is_trivially_copyable<T>::value && std::is_trivially_destructible<T>::value,
                  "SmallValueVec requires trivially copyable/destructible T");

    T* data_;
    uint32_t size_;
    uint32_t cap_;
    alignas(T) unsigned char inline_buf_[InlineCap * sizeof(T)];

    T* inline_ptr() noexcept { return reinterpret_cast<T*>(inline_buf_); }
    const T* inline_ptr() const noexcept { return reinterpret_cast<const T*>(inline_buf_); }
    bool is_inline() const noexcept { return data_ == inline_ptr(); }

    void grow(size_t min_cap) {
        if (min_cap <= cap_) return;
        size_t nc = cap_ ? size_t(cap_) : InlineCap;
        while (nc < min_cap) {
            if (nc > (std::numeric_limits<uint32_t>::max() / 2u)) { nc = min_cap; break; }
            nc *= 2u;
        }
        if (nc > std::numeric_limits<uint32_t>::max()) std::abort();
        T* nb = static_cast<T*>(std::malloc(nc * sizeof(T)));
        if (!nb) std::abort();
        if (size_) std::memcpy(nb, data_, size_t(size_) * sizeof(T));
        if (!is_inline()) std::free(data_);
        data_ = nb;
        cap_ = uint32_t(nc);
    }

public:
    using value_type = T;
    using size_type = size_t;
    using difference_type = ptrdiff_t;
    using reference = T&;
    using const_reference = const T&;
    using pointer = T*;
    using const_pointer = const T*;
    using iterator = T*;
    using const_iterator = const T*;

    SmallValueVec() noexcept : data_(inline_ptr()), size_(0), cap_(uint32_t(InlineCap)) {}

    explicit SmallValueVec(size_t n, const T& v = T{})
        : data_(inline_ptr()), size_(0), cap_(uint32_t(InlineCap)) {
        assign(n, v);
    }

    SmallValueVec(std::initializer_list<T> il)
        : data_(inline_ptr()), size_(0), cap_(uint32_t(InlineCap)) {
        assign(il.begin(), il.end());
    }

    SmallValueVec(const SmallValueVec& o)
        : data_(inline_ptr()), size_(0), cap_(uint32_t(InlineCap)) {
        if (o.size_) {
            if (o.size_ > InlineCap) grow(o.size_);
            std::memcpy(data_, o.data_, size_t(o.size_) * sizeof(T));
            size_ = o.size_;
        }
    }

    SmallValueVec(SmallValueVec&& o) noexcept
        : data_(inline_ptr()), size_(0), cap_(uint32_t(InlineCap)) {
        if (o.is_inline()) {
            if (o.size_) std::memcpy(data_, o.data_, size_t(o.size_) * sizeof(T));
            size_ = o.size_;
            o.size_ = 0;
        } else {
            data_ = o.data_;
            size_ = o.size_;
            cap_ = o.cap_;
            o.data_ = o.inline_ptr();
            o.size_ = 0;
            o.cap_ = uint32_t(InlineCap);
        }
    }

    ~SmallValueVec() noexcept {
        if (!is_inline()) std::free(data_);
    }

    SmallValueVec& operator=(const SmallValueVec& o) {
        if (this == &o) return *this;
        if (o.size_ > cap_) grow(o.size_);
        if (o.size_) std::memcpy(data_, o.data_, size_t(o.size_) * sizeof(T));
        size_ = o.size_;
        return *this;
    }

    SmallValueVec& operator=(SmallValueVec&& o) noexcept {
        if (this == &o) return *this;
        if (!is_inline()) std::free(data_);
        if (o.is_inline()) {
            data_ = inline_ptr();
            cap_ = uint32_t(InlineCap);
            if (o.size_) std::memcpy(data_, o.data_, size_t(o.size_) * sizeof(T));
            size_ = o.size_;
            o.size_ = 0;
        } else {
            data_ = o.data_;
            size_ = o.size_;
            cap_ = o.cap_;
            o.data_ = o.inline_ptr();
            o.size_ = 0;
            o.cap_ = uint32_t(InlineCap);
        }
        return *this;
    }

    SmallValueVec& operator=(std::initializer_list<T> il) {
        assign(il.begin(), il.end());
        return *this;
    }

    bool empty() const noexcept { return size_ == 0; }
    size_t size() const noexcept { return size_t(size_); }
    size_t capacity() const noexcept { return size_t(cap_); }
    bool using_heap() const noexcept { return !is_inline(); }
    static constexpr size_t inline_capacity() noexcept { return InlineCap; }

    T* data() noexcept { return data_; }
    const T* data() const noexcept { return data_; }
    iterator begin() noexcept { return data_; }
    const_iterator begin() const noexcept { return data_; }
    const_iterator cbegin() const noexcept { return data_; }
    iterator end() noexcept { return data_ + size_; }
    const_iterator end() const noexcept { return data_ + size_; }
    const_iterator cend() const noexcept { return data_ + size_; }

    reference front() noexcept { return data_[0]; }
    const_reference front() const noexcept { return data_[0]; }
    reference back() noexcept { return data_[size_ - 1u]; }
    const_reference back() const noexcept { return data_[size_ - 1u]; }
    reference operator[](size_t i) noexcept { return data_[i]; }
    const_reference operator[](size_t i) const noexcept { return data_[i]; }
    reference at(size_t i) noexcept { if (i >= size_) std::abort(); return data_[i]; }
    const_reference at(size_t i) const noexcept { if (i >= size_) std::abort(); return data_[i]; }

    void clear() noexcept { size_ = 0; }

    void reserve(size_t n) {
        if (n > cap_) grow(n);
    }

    void resize(size_t n) {
        if (n > size_) {
            if (n > cap_) grow(n);
            const T zero{};
            for (size_t i = size_; i < n; ++i) data_[i] = zero;
        }
        size_ = uint32_t(n);
    }

    void resize(size_t n, const T& v) {
        if (n > size_) {
            const T copy = v;
            if (n > cap_) grow(n);
            for (size_t i = size_; i < n; ++i) data_[i] = copy;
        }
        size_ = uint32_t(n);
    }

    void assign(size_t n, const T& v) {
        const T copy = v;
        if (n > cap_) grow(n);
        for (size_t i = 0; i < n; ++i) data_[i] = copy;
        size_ = uint32_t(n);
    }

    void assign(const T* first, const T* last) {
        const size_t n = size_t(last - first);
        if (n <= cap_) {
            if (n) std::memmove(data_, first, n * sizeof(T));
            size_ = uint32_t(n);
            return;
        }
        size_t nc = cap_ ? size_t(cap_) : InlineCap;
        while (nc < n) {
            if (nc > (std::numeric_limits<uint32_t>::max() / 2u)) { nc = n; break; }
            nc *= 2u;
        }
        if (nc > std::numeric_limits<uint32_t>::max()) std::abort();
        T* nb = static_cast<T*>(std::malloc(nc * sizeof(T)));
        if (!nb) std::abort();
        std::memcpy(nb, first, n * sizeof(T));
        if (!is_inline()) std::free(data_);
        data_ = nb;
        cap_ = uint32_t(nc);
        size_ = uint32_t(n);
    }

    void assign(std::initializer_list<T> il) {
        assign(il.begin(), il.end());
    }

    template<class InputIt, typename std::enable_if<!std::is_integral<InputIt>::value, int>::type = 0>
    void assign(InputIt first, InputIt last) {
        clear();
        for (; first != last; ++first) push_back(*first);
    }

    void push_back(const T& v) {
        if (__builtin_expect(size_ == cap_, 0)) {
            const T copy = v;
            grow(size_t(size_) + 1u);
            data_[size_++] = copy;
            return;
        }
        data_[size_++] = v;
    }

    template<class... Args>
    reference emplace_back(Args&&... args) {
        T tmp(std::forward<Args>(args)...);
        push_back(tmp);
        return data_[size_ - 1u];
    }

    void pop_back() noexcept {
        if (size_) --size_;
    }

    iterator erase(const_iterator pos) noexcept {
        const size_t idx = size_t(pos - data_);
        if (idx < size_) {
            const size_t tail = size_t(size_) - idx - 1u;
            if (tail) std::memmove(data_ + idx, data_ + idx + 1u, tail * sizeof(T));
            --size_;
        }
        return data_ + idx;
    }

    iterator erase(const_iterator first, const_iterator last) noexcept {
        const size_t idx = size_t(first - data_);
        const size_t count = size_t(last - first);
        if (count && idx < size_) {
            const size_t tail = size_t(size_) - idx - count;
            if (tail) std::memmove(data_ + idx, data_ + idx + count, tail * sizeof(T));
            size_ -= uint32_t(count);
        }
        return data_ + idx;
    }

    void swap(SmallValueVec& o) noexcept {
        if (this == &o) return;
        const bool a_in = is_inline(), b_in = o.is_inline();
        if (!a_in && !b_in) {
            std::swap(data_, o.data_);
            std::swap(size_, o.size_);
            std::swap(cap_, o.cap_);
            return;
        }
        if (a_in && b_in) {
            const size_t n1 = size_ <= InlineCap ? size_t(size_) : InlineCap;
            const size_t n2 = o.size_ <= InlineCap ? size_t(o.size_) : InlineCap;
            alignas(T) unsigned char tmp[InlineCap * sizeof(T)];
            if (n1) std::memcpy(tmp, inline_buf_, n1 * sizeof(T));
            if (n2) std::memcpy(inline_buf_, o.inline_buf_, n2 * sizeof(T));
            if (n1) std::memcpy(o.inline_buf_, tmp, n1 * sizeof(T));
            std::swap(size_, o.size_);
            return;
        }
        if (a_in && !b_in) {
            const size_t n1 = size_ <= InlineCap ? size_t(size_) : InlineCap;
            T* heap_p = o.data_;
            const uint32_t heap_sz = o.size_, heap_cap = o.cap_;
            o.data_ = o.inline_ptr();
            o.cap_ = uint32_t(InlineCap);
            if (n1) std::memcpy(o.inline_buf_, inline_buf_, n1 * sizeof(T));
            o.size_ = size_;
            data_ = heap_p;
            size_ = heap_sz;
            cap_ = heap_cap;
            return;
        }
        o.swap(*this);
    }
};
