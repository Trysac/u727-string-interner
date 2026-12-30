// Compares the time to compare long names with the time to compare their symbols. It is hidden: it runs only when it is
// asked for with the tag [timing]. It prints its numbers and does not assert a time.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "trysac/string_interner/interner.hpp"

using namespace trysac::string_interner;

namespace {

// Counts the equal pairs of `values` and prints the time it took.
template <typename Value>
std::size_t time_equal_pairs(std::string_view name, const std::vector<Value>& values) {
  const auto start = std::chrono::steady_clock::now();
  std::size_t equal = 0;
  for (const Value& left : values) {
    for (const Value& right : values) {
      if (left == right) {
        ++equal;
      }
    }
  }
  const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
  std::cout << name << ": " << values.size() * values.size() << " comparisons in " << elapsed.count() << " ms\n";
  return equal;
}

}  // namespace

TEST_CASE("time to compare names and symbols", "[.][timing]") {
  constexpr int kNames = 4000;
  constexpr int kDistinct = 1000;
  Interner interner;
  std::vector<std::string> names;
  std::vector<Symbol> symbols;
  for (int i = 0; i < kNames; ++i) {
    names.push_back(std::string(100, 'n') + std::to_string(kDistinct + (i % kDistinct)));
    symbols.push_back(interner.intern(names.back()));
  }

  CHECK(time_equal_pairs("std::string", names) == time_equal_pairs("Symbol", symbols));
}
