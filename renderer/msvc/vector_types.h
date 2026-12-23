// The vector types of game/ee/ee.h for the Microsoft compiler, which has no vector_size, no 128-bit integer, and no casts
// between its own __m128 and __m128i. CMakeLists.txt puts this file in the place of ee.h's type definitions; all
// arithmetic stays where it is. Only the sources of the vector programs may include it: the two macros at the end change
// what every later header would see.
#pragma once

#include <bit>
#include <intrin.h>
#include <smmintrin.h>
#include <stdint.h>
#include <string.h>
#include <type_traits>

template <class T> struct ee_vector {
    static constexpr int lanes = 16 / sizeof(T);
    __m128 value;

    ee_vector() = default;
    // The casts and the ways to make a vector are written out: through memory, the processor waits for each of them.
    explicit ee_vector(__m128 v) : value(v) {}
    explicit ee_vector(__m128i v) : value(_mm_castsi128_ps(v)) {}
    template <class Other> explicit ee_vector(ee_vector<Other> v) : value(v.value) {}
    template <class From> requires(sizeof(From) == 16) explicit ee_vector(From from) : value(std::bit_cast<__m128>(from)) {}
    template <class... Lane> requires(sizeof...(Lane) == lanes) ee_vector(Lane... lane) {
        if constexpr (std::is_same_v<T, float>) value = _mm_setr_ps(static_cast<float>(lane)...);
        else if constexpr (sizeof(T) == 4) value = _mm_castsi128_ps(_mm_setr_epi32(static_cast<int>(lane)...));
        else {
            const T all[] = {static_cast<T>(lane)...};
            memcpy(&value, all, 16);
        }
    }
    T& operator[](int lane) { return reinterpret_cast<T*>(&value)[lane]; }
    T operator[](int lane) const { return reinterpret_cast<const T*>(&value)[lane]; }

    static ee_vector all(T v) {
        if constexpr (std::is_same_v<T, float>) return ee_vector(_mm_set1_ps(v));
        else if constexpr (sizeof(T) == 4) return ee_vector(_mm_set1_epi32(static_cast<int>(v)));
        else {
            ee_vector r;
            for (int i = 0; i < lanes; ++i) r[i] = v;
            return r;
        }
    }
    friend ee_vector operator&(ee_vector a, ee_vector b) { return ee_vector(_mm_and_ps(a.value, b.value)); }
    friend ee_vector operator|(ee_vector a, ee_vector b) { return ee_vector(_mm_or_ps(a.value, b.value)); }
    friend ee_vector operator^(ee_vector a, ee_vector b) { return ee_vector(_mm_xor_ps(a.value, b.value)); }
    friend ee_vector operator&(ee_vector a, T b) { return a & all(b); }
    friend ee_vector operator~(ee_vector a) { return a ^ all(static_cast<T>(~T{})); }
    friend ee_vector operator+(ee_vector a, ee_vector b) {
        for (int i = 0; i < lanes; ++i) a[i] = static_cast<T>(a[i] + b[i]);
        return a;
    }
    friend ee_vector operator-(ee_vector a, ee_vector b) {
        for (int i = 0; i < lanes; ++i) a[i] = static_cast<T>(a[i] - b[i]);
        return a;
    }
};

typedef ee_vector<float> ee_v4;
typedef ee_vector<int32_t> ee_i4;
typedef ee_vector<uint32_t> ee_u4;
typedef ee_vector<int16_t> ee_h8;
typedef ee_vector<uint16_t> ee_uh8;
typedef ee_vector<int8_t> ee_b16;
typedef ee_vector<uint8_t> ee_ub16;
typedef ee_vector<int64_t> ee_d2;
typedef ee_vector<uint64_t> ee_ud2;

struct ee_u128 {
    uint64_t low = 0, high = 0;

    ee_u128() = default;
    ee_u128(uint64_t v) : low(v) {}
    ee_u128(uint64_t l, uint64_t h) : low(l), high(h) {}
    explicit operator uint64_t() const { return low; }
    friend ee_u128 operator|(ee_u128 a, ee_u128 b) { return {a.low | b.low, a.high | b.high}; }
    friend ee_u128 operator*(ee_u128 a, uint64_t b) {
        ee_u128 r;
        r.low = _umul128(a.low, b, &r.high);
        r.high += a.high * b;
        return r;
    }
    friend ee_u128 operator>>(ee_u128 a, uint32_t n) { // n below 128, as for the built-in type
        if (n >= 64) return {a.high >> (n - 64), 0};
        return n ? ee_u128{a.low >> n | a.high << (64 - n), a.high >> n} : a;
    }
    friend ee_u128 operator<<(ee_u128 a, uint32_t n) {
        if (n >= 64) return {0, a.low << (n - 64)};
        return n ? ee_u128{a.low << n, a.high << n | a.low >> (64 - n)} : a;
    }
};

// ---- the functions that ee.h expects to be built in

inline void __builtin_memcpy(void* to, const void* from, size_t size) { memcpy(to, from, size); }
inline int __builtin_clz(uint32_t v) { // v is not 0
    unsigned long bit;
    _BitScanReverse(&bit, v);
    return 31 - static_cast<int>(bit);
}
inline int __builtin_clzll(uint64_t v) {
    unsigned long bit;
    _BitScanReverse64(&bit, v);
    return 63 - static_cast<int>(bit);
}
template <class T, class... Lane> T __builtin_shufflevector(T a, T b, Lane... lane) {
    return T((lane < T::lanes ? a[lane] : b[lane - T::lanes])...);
}

// ---- __m128 and __m128i that can be cast to each other and to the types above

struct ee_floats {
    __m128 value;
    ee_floats(__m128 v) : value(v) {}
    explicit ee_floats(__m128i v) : value(_mm_castsi128_ps(v)) {}
    template <class T> explicit ee_floats(ee_vector<T> v) : value(v.value) {}
    explicit ee_floats(struct ee_integers v);
    operator __m128() const { return value; }
};
struct ee_integers {
    __m128i value;
    ee_integers(__m128i v) : value(v) {}
    explicit ee_integers(__m128 v) : value(_mm_castps_si128(v)) {}
    explicit ee_integers(ee_floats v) : value(_mm_castps_si128(v.value)) {}
    template <class T> explicit ee_integers(ee_vector<T> v) : value(_mm_castps_si128(v.value)) {}
    operator __m128i() const { return value; }
};
inline ee_floats::ee_floats(ee_integers v) : value(_mm_castsi128_ps(v.value)) {}
#define __m128 ee_floats
#define __m128i ee_integers
