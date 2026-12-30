#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "trysac/string_interner/interner.hpp"

using namespace trysac::string_interner;

namespace {

void patch_u32(std::string& data, std::size_t offset, std::uint32_t value) {
  const std::array<char, 4> bytes = {
      static_cast<char>(value & 0xffU),
      static_cast<char>((value >> 8U) & 0xffU),
      static_cast<char>((value >> 16U) & 0xffU),
      static_cast<char>((value >> 24U) & 0xffU),
  };
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    data.at(offset + i) = bytes.at(i);
  }
}

}  // namespace

TEST_CASE("Interner returns same symbol for equal text", "[interner]") {
  Interner names;
  const Symbol a = names.intern("player");
  const Symbol b = names.intern("player");
  REQUIRE(a == b);
  REQUIRE(names.view(a) == "player");
}

TEST_CASE("view stays valid after 100,000 insertions", "[interner]") {
  Interner names;
  const auto first_symbol = names.intern("first");
  const auto first_view_before = names.view(first_symbol);
  const char* const addr_before = first_view_before.data();

  for (int i = 0; i < 100000; ++i) {
    names.intern("string_" + std::to_string(i));
  }

  const auto first_view_after = names.view(first_symbol);
  REQUIRE(first_view_after.data() == addr_before);
  REQUIRE(first_view_after == "first");
}

TEST_CASE("Symbol has 4 bytes, equality, std::hash, and default empty", "[symbol]") {
  static_assert(sizeof(Symbol) == 4);
  const Symbol a(42);
  const Symbol b(42);
  const Symbol c(43);
  REQUIRE(a == b);
  REQUIRE(a != c);
  const SymbolHash hasher{};
  REQUIRE(hasher(a) == hasher(b));
  const std::hash<Symbol> std_hasher{};
  REQUIRE(std_hasher(a) == std_hasher(b));
  REQUIRE(std_hasher(a) == hasher(a));
  const Symbol empty;
  REQUIRE(empty == Symbol{});
  REQUIRE(empty.id() == 0);
}

TEST_CASE("find returns std::optional<Symbol> and never inserts", "[interner]") {
  const Interner names;
  const auto before_count = names.stats().count;
  const std::optional<Symbol> missing = names.find("x");
  REQUIRE(missing == std::nullopt);
  REQUIRE(names.find("x") == std::nullopt);
  REQUIRE(names.stats().count == before_count);
}

TEST_CASE("zero bytes and empty text work", "[interner]") {
  Interner names;
  const std::string with_zero("a\0b", 3);
  const auto sym = names.intern(with_zero);
  const auto view = names.view(sym);
  REQUIRE(view.size() == 3);
  REQUIRE(view.at(0) == 'a');
  REQUIRE(view.at(1) == '\0');
  REQUIRE(view.at(2) == 'b');

  const auto empty_sym = names.intern("");
  REQUIRE(empty_sym == Symbol{});
  REQUIRE(names.view(empty_sym).empty());
  REQUIRE(names.find("") == Symbol{});
}

TEST_CASE("stable_id is constexpr and correct for 'a'", "[stable]") {
  static_assert(stable_id("a") == 0xaf63dc4c8601ec8cULL);
  REQUIRE(stable_id("a") == 0xaf63dc4c8601ec8cULL);
  // stable_id32 also deterministic
  REQUIRE(stable_id32("a") == stable_id32("a"));
}

TEST_CASE("StableRegistry collision throws HashCollision with both texts", "[stable]") {
  StableRegistry registry([](std::string_view) -> std::uint32_t { return 42; });
  const Symbol first = registry.StableRegistry::add("first text");
  REQUIRE(first.id() == 42);
  REQUIRE_THROWS_MATCHES(static_cast<void>(registry.add("second text")), HashCollision,
                         Catch::Matchers::Message("hash collision between 'first text' and 'second text'"));
  try {
    registry.add("second text");
    FAIL("expected HashCollision");
  } catch (const HashCollision& e) {
    REQUIRE(e.first_text() == "first text");
    REQUIRE(e.second_text() == "second text");
    REQUIRE(std::string(e.code()) == "hash_collision");
  }
}

TEST_CASE("long colliding texts are truncated in the error message", "[stable]") {
  const std::string long_a(100, 'a');
  const std::string long_b(100, 'b');
  StableRegistry registry([](std::string_view) -> std::uint32_t { return 7; });
  const Symbol sym = registry.add(long_a);
  REQUIRE(sym.id() == 7);
  try {
    registry.add(long_b);
    FAIL("expected HashCollision");
  } catch (const HashCollision& e) {
    REQUIRE(e.first_text() == long_a);
    REQUIRE(e.second_text() == long_b);
    REQUIRE(e.code() != nullptr);
  }
}

TEST_CASE("StableRegistry default hash, find, view and stats", "[stable]") {
  StableRegistry registry;
  const auto sym = registry.add("player");
  REQUIRE(sym.id() == stable_id32("player"));
  const auto again = registry.add("player");
  REQUIRE(again == sym);
  REQUIRE(registry.find("player") == sym);
  REQUIRE(registry.find("missing") == std::nullopt);
  REQUIRE(registry.find("") == Symbol{});
  REQUIRE(registry.view(sym) == "player");
  REQUIRE(registry.view(Symbol{}).empty());
  const auto empty = registry.add("");
  REQUIRE(empty == Symbol{});
  const auto s = registry.stats();
  REQUIRE(s.count == 1);
  REQUIRE(s.bytes == 6);
  REQUIRE(s.saved_bytes == 6);
  REQUIRE_THROWS_AS(registry.view(Symbol{9999}), InternerError);

  // A hash of 0 is remapped to id 1 because 0 is reserved for the empty string.
  StableRegistry zero_registry([](std::string_view) -> std::uint32_t { return 0; });
  const auto zero_sym = zero_registry.add("zero");
  REQUIRE(zero_sym.id() == 1);
  REQUIRE(zero_registry.view(zero_sym) == "zero");
}

TEST_CASE("StableRegistry save, load and move keep ids", "[stable][serialization]") {
  StableRegistry registry;
  const auto sym_a = registry.add("alpha");
  const auto sym_b = registry.add("beta");
  std::stringstream buffer;
  registry.save(buffer);

  const StableRegistry loaded = StableRegistry::load(buffer);
  REQUIRE(loaded.find("alpha") == sym_a);
  REQUIRE(loaded.find("beta") == sym_b);
  REQUIRE(loaded.view(sym_a) == "alpha");
  REQUIRE(loaded.view(sym_b) == "beta");

  std::stringstream rewritten;
  loaded.save(rewritten);
  const StableRegistry reloaded =
      StableRegistry::load(rewritten, [](std::string_view text) { return stable_id32(text); });
  REQUIRE(reloaded.find("alpha") == sym_a);

  StableRegistry movable;
  const auto sym_c = movable.add("gamma");
  const StableRegistry moved(std::move(movable));
  REQUIRE(moved.find("gamma") == sym_c);

  StableRegistry to_assign;
  const auto sym_d = to_assign.add("delta");
  StableRegistry assigned;
  assigned = std::move(to_assign);
  REQUIRE(assigned.find("delta") == sym_d);
}

TEST_CASE("StableRegistry load rejects damaged data", "[stable][serialization]") {
  StableRegistry registry;
  registry.add("alpha");
  registry.add("beta");
  std::stringstream buffer;
  registry.save(buffer);
  const std::string valid = buffer.str();

  {
    std::string bad_magic = valid;
    bad_magic.at(0) = 'X';
    std::stringstream s(bad_magic);
    REQUIRE_THROWS_AS(StableRegistry::load(s), InternerError);
  }
  {
    std::string bad_version = valid;
    patch_u32(bad_version, 8, 99);
    std::stringstream s(bad_version);
    REQUIRE_THROWS_AS(StableRegistry::load(s), InternerError);
  }
  {
    std::string huge_count = valid;
    patch_u32(huge_count, 12, 20000000);
    std::stringstream s(huge_count);
    REQUIRE_THROWS_AS(StableRegistry::load(s), InternerError);
  }
  {
    const std::string truncated = valid.substr(0, valid.size() / 2);
    std::stringstream s(truncated);
    REQUIRE_THROWS_AS(StableRegistry::load(s), InternerError);
  }
  {
    std::string zero_id = valid;
    patch_u32(zero_id, 16, 0);
    std::stringstream s(zero_id);
    REQUIRE_THROWS_AS(StableRegistry::load(s), InternerError);
  }
  {
    std::string empty_text = valid;
    patch_u32(empty_text, 20, 0);
    std::stringstream s(empty_text);
    REQUIRE_THROWS_AS(StableRegistry::load(s), InternerError);
  }
  {
    std::string huge_len = valid;
    patch_u32(huge_len, 20, 0x7fffffffU);
    std::stringstream s(huge_len);
    REQUIRE_THROWS_AS(StableRegistry::load(s), InternerError);
  }
  {
    // Both texts are 5 bytes long, so the second entry starts at byte 16 + 4 + 4 + 5 = 29.
    std::string duplicate = valid;
    for (std::size_t i = 0; i < 4; ++i) {
      duplicate.at(29 + i) = duplicate.at(16 + i);
    }
    std::stringstream s(duplicate);
    REQUIRE_THROWS_AS(StableRegistry::load(s), InternerError);
  }
}

TEST_CASE("save and load preserve ids", "[serialization]") {
  Interner original;
  const auto sym_a = original.intern("alpha");
  const auto sym_b = original.intern("beta");
  std::stringstream buffer;
  original.save(buffer);

  const Interner loaded = Interner::load(buffer);
  REQUIRE(loaded.find("alpha") == sym_a);
  REQUIRE(loaded.find("beta") == sym_b);
  REQUIRE(loaded.view(sym_a) == "alpha");
  REQUIRE(loaded.view(sym_b) == "beta");
}

TEST_CASE("damaged data throws InternerError", "[serialization]") {
  Interner original;
  original.intern("data");
  std::stringstream buffer;
  original.save(buffer);
  const std::string serialized = buffer.str();

  // Truncated
  const std::string truncated = serialized.substr(0, serialized.size() / 2);
  std::stringstream truncated_stream(truncated);
  REQUIRE_THROWS_AS(Interner::load(truncated_stream), InternerError);

  // Bad magic
  std::string bad = serialized;
  bad.at(0) = 'X';
  std::stringstream bad_stream(bad);
  REQUIRE_THROWS_AS(Interner::load(bad_stream), InternerError);
}

TEST_CASE("Interner load rejects malformed entries", "[serialization]") {
  Interner original;
  original.intern("aa");
  original.intern("bb");
  std::stringstream buffer;
  original.save(buffer);
  const std::string valid = buffer.str();

  {
    std::string bad_version = valid;
    patch_u32(bad_version, 8, 2);
    std::stringstream s(bad_version);
    REQUIRE_THROWS_AS(Interner::load(s), InternerError);
  }
  {
    std::string huge_count = valid;
    patch_u32(huge_count, 12, 20000000);
    std::stringstream s(huge_count);
    REQUIRE_THROWS_AS(Interner::load(s), InternerError);
  }
  {
    std::string zero_id = valid;
    patch_u32(zero_id, 16, 0);
    std::stringstream s(zero_id);
    REQUIRE_THROWS_AS(Interner::load(s), InternerError);
  }
  {
    std::string empty_text = valid;
    patch_u32(empty_text, 20, 0);
    std::stringstream s(empty_text);
    REQUIRE_THROWS_AS(Interner::load(s), InternerError);
  }
  {
    std::string huge_len = valid;
    patch_u32(huge_len, 20, 0x7fffffffU);
    std::stringstream s(huge_len);
    REQUIRE_THROWS_AS(Interner::load(s), InternerError);
  }
  {
    // Both texts are 2 bytes long, so the second entry starts at byte 16 + 4 + 4 + 2 = 26.
    std::string duplicate = valid;
    patch_u32(duplicate, 26, 1);
    std::stringstream s(duplicate);
    REQUIRE_THROWS_AS(Interner::load(s), InternerError);
  }
}

TEST_CASE("Interner unknown symbol throws and moves keep entries", "[interner]") {
  Interner original;
  const auto sym = original.intern("gamma");
  REQUIRE_THROWS_AS(original.view(Symbol{7777}), InternerError);
  Interner moved(std::move(original));
  REQUIRE(moved.find("gamma") == sym);
  Interner target;
  target = std::move(moved);
  REQUIRE(target.view(sym) == "gamma");
}

TEST_CASE("ConcurrentInterner gives one id per text with 8 threads", "[concurrent]") {
  constexpr int kThreads = 8;
  constexpr int kWords = 10000;
  ConcurrentInterner interner;
  std::vector<std::vector<Symbol>> thread_symbols(kThreads);

  const auto worker = [&](int thread_idx) {
    thread_symbols.at(thread_idx).reserve(kWords);
    for (int i = 0; i < kWords; ++i) {
      const std::string word = "word_" + std::to_string(i);
      thread_symbols.at(thread_idx).push_back(interner.intern(word));
    }
  };

  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back(worker, t);
  }
  for (auto& t : threads) {
    t.join();
  }

  // check all threads got same symbol for each word
  for (int i = 0; i < kWords; ++i) {
    const Symbol expected = thread_symbols.at(0).at(i);
    for (int t = 1; t < kThreads; ++t) {
      REQUIRE(thread_symbols.at(t).at(i) == expected);
    }
    REQUIRE(interner.view(expected) == "word_" + std::to_string(i));
  }
}

TEST_CASE("ConcurrentInterner find stats save load and move", "[concurrent]") {
  ConcurrentInterner interner;
  const auto sym = interner.intern("threaded");
  REQUIRE(interner.find("threaded") == sym);
  REQUIRE(interner.find("absent") == std::nullopt);
  REQUIRE(interner.stats().count == 1);
  std::stringstream buffer;
  interner.save(buffer);

  const ConcurrentInterner loaded = ConcurrentInterner::load(buffer);
  REQUIRE(loaded.find("threaded") == sym);
  REQUIRE(loaded.view(sym) == "threaded");

  ConcurrentInterner moved(std::move(interner));
  REQUIRE(moved.view(sym) == "threaded");
  ConcurrentInterner assigned;
  assigned = std::move(moved);
  REQUIRE(assigned.view(sym) == "threaded");
}

TEST_CASE("stats count bytes saved_bytes and max_bytes limit", "[stats]") {
  Interner interner(10);
  interner.intern("abc");
  interner.intern("abc");
  const auto s = interner.stats();
  REQUIRE(s.count == 1);
  REQUIRE(s.bytes == 3);
  REQUIRE(s.saved_bytes == 3);

  // 3 unique bytes stored so far; an 8-byte string would push the total to 11 > 10.
  REQUIRE_THROWS_MATCHES(static_cast<void>(interner.intern("defghijk")), InternerError,
                         Catch::Matchers::Message("limit exceeded"));
  REQUIRE(interner.find("defghijk") == std::nullopt);
  REQUIRE(interner.stats().bytes == 3);
}
