#pragma once
// A tiny test helper, so the engine needs no third-party test framework.

#include <cmath>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace dmtest {

struct Case {
  const char* name;
  std::function<void()> fn;
};

inline std::vector<Case>& cases() {
  static std::vector<Case> all;
  return all;
}

inline int& failures() {
  static int n = 0;
  return n;
}

struct Register {
  Register(const char* name, std::function<void()> fn) { cases().push_back({name, std::move(fn)}); }
};

inline void fail(const char* file, int line, const std::string& what) {
  ++failures();
  std::cerr << file << ":" << line << ": FAILED: " << what << "\n";
}

}  // namespace dmtest

#define DM_CAT2(a, b) a##b
#define DM_CAT(a, b) DM_CAT2(a, b)
#define TEST(name)                                                        \
  static void DM_CAT(test_, name)();                                      \
  static dmtest::Register DM_CAT(reg_, name)(#name, DM_CAT(test_, name)); \
  static void DM_CAT(test_, name)()

#define CHECK(cond) \
  do { if (!(cond)) dmtest::fail(__FILE__, __LINE__, #cond); } while (0)

#define CHECK_EQ(a, b)                                                                    \
  do {                                                                                    \
    const auto& va_ = (a);                                                                \
    const auto& vb_ = (b);                                                                \
    if (!(va_ == vb_)) dmtest::fail(__FILE__, __LINE__, std::string(#a " == " #b));       \
  } while (0)

#define CHECK_NEAR(a, b, tol)                                                             \
  do {                                                                                    \
    const double va_ = (a), vb_ = (b);                                                    \
    if (!(std::fabs(va_ - vb_) <= (tol)))                                                 \
      dmtest::fail(__FILE__, __LINE__, std::string(#a " ~= " #b " (got ") +               \
                   std::to_string(va_) + " vs " + std::to_string(vb_) + ")");             \
  } while (0)
