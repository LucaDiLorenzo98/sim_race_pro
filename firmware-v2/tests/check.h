// Tiny test harness: TEST(name) { CHECK(...); }
#pragma once
#include <cmath>
#include <cstdio>
#include <vector>

struct TestCase { const char* name; void (*run)(); };
std::vector<TestCase>& test_cases();
extern int g_failures;
struct TestRegister {
  TestRegister(const char* name, void (*run)()) { test_cases().push_back({name, run}); }
};
#define TEST(name)                                   \
  static void test_##name();                         \
  static TestRegister reg_##name(#name, test_##name); \
  static void test_##name()
#define CHECK(cond)                                                      \
  do {                                                                   \
    if (!(cond)) {                                                       \
      ++g_failures;                                                      \
      std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
    }                                                                    \
  } while (0)
#define CHECK_NEAR(a, b, tol)                                                        \
  do {                                                                               \
    const double va = (a), vb = (b);                                                 \
    if (!(std::fabs(va - vb) <= (tol))) {                                            \
      ++g_failures;                                                                  \
      std::printf("  FAIL %s:%d: %s = %g, expected %g\n", __FILE__, __LINE__, #a, va, vb); \
    }                                                                                \
  } while (0)
