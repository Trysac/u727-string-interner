#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "trysac/string_interner/interner.hpp"

using namespace trysac::string_interner;

TEST_CASE("model_check", "[model]") {
  // Simple LCG for deterministic pseudo-randomness
  constexpr std::uint64_t kSeed = 20260101;
  std::uint64_t state = kSeed;
  const auto next_rand = [&state] {
    state = (state * 6364136223846793005ULL) + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 32U);
  };

  Interner interner;
  std::unordered_map<std::string, Symbol> model;
  std::uint32_t next_model_id = 1;

  constexpr int kOperations = 100000;
  for (int i = 0; i < kOperations; ++i) {
    const std::uint32_t op = next_rand() % 3U;
    const int val = static_cast<int>(next_rand() % 100U);
    const std::string text = "key_" + std::to_string(val);

    if (op == 0) {
      // intern
      const auto actual = interner.intern(text);
      const auto it = model.find(text);
      if (it == model.end()) {
        const Symbol expected{next_model_id++};
        model.emplace(text, expected);
        REQUIRE(actual == expected);
      } else {
        REQUIRE(actual == it->second);
      }
      REQUIRE(interner.view(actual) == text);
    } else if (op == 1) {
      // find
      const auto actual = interner.find(text);
      const auto it = model.find(text);
      if (it == model.end()) {
        REQUIRE(!actual.has_value());
      } else {
        REQUIRE(actual.has_value());
        REQUIRE(actual == it->second);
      }
    } else {
      // view a random existing symbol
      if (!model.empty()) {
        // choose a random text from the model
        auto it = model.begin();
        std::advance(it, static_cast<int>(next_rand() % model.size()));
        const Symbol sym = it->second;
        REQUIRE(interner.view(sym) == it->first);
      }
    }
  }

  // Final consistency
  const auto stats = interner.stats();
  REQUIRE(stats.count == model.size());
}
