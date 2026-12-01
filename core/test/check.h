#pragma once

// A minimal test runner: TEST(name) { CHECK(...); } registers itself;
// main() in tests.cpp runs them all (or the ones whose names contain argv[1]).

#include <math.h>
#include <stdio.h>
#include <vector>

namespace check {

struct Test {
    const char* name;
    void (*fn)();
};

inline std::vector<Test>& registry(){
    static std::vector<Test> r;
    return r;
}

struct Register {
    Register(const char* n, void (*f)()){ registry().push_back({n, f}); }
};

inline int& failures(){
    static int f = 0;
    return f;
}

inline int& checks(){
    static int c = 0;
    return c;
}

}  // namespace check

#define TEST(name)                                                   \
    static void test_##name();                                       \
    static check::Register reg_##name(#name, test_##name);           \
    static void test_##name()

#define CHECK(cond)                                                                    \
    do {                                                                               \
        check::checks()++;                                                             \
        if (!(cond)){                                                                  \
            check::failures()++;                                                       \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                   \
        }                                                                              \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                          \
    do {                                                                               \
        check::checks()++;                                                             \
        const double va_ = (a), vb_ = (b);                                             \
        if (!(fabs(va_ - vb_) <= (tol))){                                              \
            check::failures()++;                                                       \
            printf("  FAIL %s:%d: %s = %.6g, expected %.6g +- %.3g\n", __FILE__, __LINE__, \
                   #a, va_, vb_, static_cast<double>(tol));                            \
        }                                                                              \
    } while (0)
