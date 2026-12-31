#include "check.hpp"

int main() {
  for (const auto& c : dmtest::cases()) {
    const int before = dmtest::failures();
    c.fn();
    std::cout << (dmtest::failures() == before ? "ok   " : "FAIL ") << c.name << "\n";
  }
  std::cout << dmtest::cases().size() << " tests, " << dmtest::failures() << " failed checks\n";
  return dmtest::failures() == 0 ? 0 : 1;
}
