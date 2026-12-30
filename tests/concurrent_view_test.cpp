// Readers use `view` and `find` while other threads add texts.
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "trysac/string_interner/interner.hpp"

using namespace trysac::string_interner;

TEST_CASE("view returns the right text while other threads intern", "[concurrent]") {
  constexpr int kReaders = 4;
  constexpr int kTexts = 20000;
  ConcurrentInterner names;
  const Symbol first = names.intern("first");
  std::atomic<int> wrong{0};

  std::vector<std::thread> threads;
  threads.reserve(kReaders + 1);
  threads.emplace_back([&names] {
    for (int i = 0; i < kTexts; ++i) {
      names.intern("text_" + std::to_string(i));
    }
  });
  for (int reader = 0; reader < kReaders; ++reader) {
    threads.emplace_back([&names, &wrong, first] {
      for (int i = 0; i < kTexts; ++i) {
        if (names.view(first) != "first" || names.find("first") != first) {
          ++wrong;
        }
      }
    });
  }
  for (std::thread& thread : threads) {
    thread.join();
  }

  CHECK(wrong == 0);
  CHECK(names.stats().count == kTexts + 1);
}
