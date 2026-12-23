// A row of plain values that grows. Unlike std::vector it does not fill new places first: whoever makes room writes it.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

namespace renderer {

template <class T>
class Buffer {
    static_assert(std::is_trivially_copyable_v<T> && alignof(T) <= alignof(std::max_align_t));

public:
    static constexpr std::size_t behind = 64; // bytes behind the end that may be read, so that a load can be as wide as it likes

    Buffer() = default;
    ~Buffer() { std::free(data_); }
    Buffer(Buffer&& other) noexcept
        : data_(std::exchange(other.data_, nullptr)), size_(std::exchange(other.size_, 0)), room_(std::exchange(other.room_, 0)) {}
    Buffer& operator=(Buffer&& other) noexcept {
        std::swap(data_, other.data_), std::swap(size_, other.size_), std::swap(room_, other.room_);
        return *this;
    }

    [[nodiscard]] T* data() { return data_; }
    [[nodiscard]] const T* data() const { return data_; }
    [[nodiscard]] std::size_t size() const { return size_; }
    [[nodiscard]] bool empty() const { return !size_; }
    [[nodiscard]] operator std::span<const T>() const { return {data_, size_}; }
    void clear() { size_ = 0; }

    // Room for `count` more. The places from data() + size() on may be written then, and take() makes them part of the row.
    T* room(std::size_t count) {
        if (count > room_ - size_) grow(size_ + count);
        return data_ + size_;
    }
    void take(std::size_t count) { size_ += count; }
    void push(const T& value) {
        const T copy = value; // it may lie in this row
        *room(1) = copy, ++size_;
    }

private:
    void grow(std::size_t least) {
        const auto wanted = std::max({least, room_ * 2, std::size_t{4096} / sizeof(T) + 1});
        auto* const larger = static_cast<T*>(std::realloc(data_, wanted * sizeof(T) + behind));
        if (!larger) throw std::bad_alloc();
        data_ = larger, room_ = wanted;
    }
    T* data_ = nullptr;
    std::size_t size_ = 0, room_ = 0;
};

} // namespace renderer
