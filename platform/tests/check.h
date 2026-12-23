// The smallest thing that can count what went wrong.
#pragma once

#include <cstdio>
#include <iostream>
#include <utility>

inline int checks = 0, failures = 0;

inline void check_that(bool good, const char* file, int line, const char* what) {
    ++checks;
    if (!good) ++failures, std::printf("%s:%d: %s\n", file, line, what);
}

template <class A, class B>
void check_same(A a, B b, const char* file, int line, const char* what) { // whole numbers of any kind
    ++checks;
    if (!std::cmp_equal(+a, +b)) ++failures, std::cout << file << ":" << line << ": " << what << " is " << +a << ", not " << +b << std::endl;
}

#define CHECK(...) check_that(static_cast<bool>(__VA_ARGS__), __FILE__, __LINE__, #__VA_ARGS__)
#define SAME(a, b) check_same((a), (b), __FILE__, __LINE__, #a)

inline int result(const char* name) {
    std::printf("%s: %d checks, %d failed\n", name, checks, failures);
    return failures ? 1 : 0;
}
