#include <cstring>

#include "check.h"

int g_failures = 0;
std::vector<TestCase>& test_cases() {
  static std::vector<TestCase> cases;
  return cases;
}

int main(int argc, char** argv) {
  int run = 0, bad = 0;
  for (const TestCase& t : test_cases()) {
    if (argc > 1 && !std::strstr(t.name, argv[1])) continue;
    const int before = g_failures;
    std::printf("%s\n", t.name);
    t.run();
    ++run;
    if (g_failures != before) ++bad;
  }
  std::printf("%d tests, %d failed\n", run, bad);
  return bad || run == 0 ? 1 : 0;
}
