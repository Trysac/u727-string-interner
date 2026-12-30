// What `load` accepts and rejects, with streams whose checksum is right and whose content is wrong.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "trysac/string_interner/interner.hpp"

using namespace trysac::string_interner;
using Catch::Matchers::Message;

namespace {

struct Entry {
  std::uint32_t id = 0;
  std::string text;
};

std::string little_endian(std::uint64_t value, std::size_t size) {
  std::string bytes;
  for (std::size_t i = 0; i < size; ++i) {
    bytes.push_back(static_cast<char>((value >> (8U * i)) & 0xffU));
  }
  return bytes;
}

// The documented format, written without the library.
std::string stream_of(const std::vector<Entry>& entries) {
  std::string data = "TRSINT01" + little_endian(1, 4) + little_endian(entries.size(), 4);
  for (const Entry& entry : entries) {
    data += little_endian(entry.id, 4) + little_endian(entry.text.size(), 4) + entry.text;
  }
  return data + little_endian(stable_id(data), 8);
}

template <typename Table>
std::string saved(const Table& table) {
  std::ostringstream out;
  table.save(out);
  return out.str();
}

Interner load_interner(const std::string& data) {
  std::istringstream in(data);
  return Interner::load(in);
}

StableRegistry load_registry(const std::string& data) {
  std::istringstream in(data);
  return StableRegistry::load(in);
}

}  // namespace

TEST_CASE("the stream has the documented bytes", "[serialization]") {
  Interner names;
  names.intern("player");
  names.intern("enemy");
  CHECK(saved(names) == stream_of({{.id = 1, .text = "player"}, {.id = 2, .text = "enemy"}}));

  StableRegistry registry;
  registry.add("player");
  CHECK(saved(registry) == stream_of({{.id = stable_id32("player"), .text = "player"}}));
}

TEST_CASE("each flipped byte of a stream is rejected", "[serialization]") {
  Interner names;
  names.intern("player");
  names.intern("enemy");
  const std::string valid = saved(names);
  for (std::size_t i = 0; i < valid.size(); ++i) {
    std::string damaged = valid;
    damaged.at(i) = static_cast<char>(static_cast<unsigned char>(damaged.at(i)) ^ 0x01U);
    INFO("byte " << i);
    CHECK_THROWS_AS(load_interner(damaged), InternerError);
  }
}

TEST_CASE("each truncated stream is rejected", "[serialization]") {
  Interner names;
  names.intern("player");
  const std::string valid = saved(names);
  for (std::size_t size = 0; size < valid.size(); ++size) {
    INFO("size " << size);
    CHECK_THROWS_MATCHES(load_interner(valid.substr(0, size)), InternerError, Message("truncated stream"));
  }
}

TEST_CASE("a changed text is reported by the checksum", "[serialization]") {
  Interner names;
  names.intern("player");
  std::string damaged = saved(names);
  damaged.at(24) = 'q';
  CHECK_THROWS_MATCHES(load_interner(damaged), InternerError, Message("the checksum does not match"));
}

TEST_CASE("load rejects one text under two ids", "[serialization]") {
  CHECK_THROWS_MATCHES(load_interner(stream_of({{.id = 1, .text = "same"}, {.id = 2, .text = "same"}})), InternerError,
                       Message("duplicate entry in the stream"));
  const std::uint32_t id = stable_id32("same");
  CHECK_THROWS_MATCHES(load_registry(stream_of({{.id = id, .text = "same"}, {.id = id, .text = "same"}})),
                       InternerError, Message("duplicate entry in the stream"));
}

TEST_CASE("load rejects ids that the library does not give", "[serialization]") {
  const auto* const wrong_id = "a stored id does not belong to its text";
  CHECK_THROWS_MATCHES(load_interner(stream_of({{.id = 0, .text = "a"}})), InternerError, Message(wrong_id));
  CHECK_THROWS_MATCHES(load_interner(stream_of({{.id = 7, .text = "a"}})), InternerError, Message(wrong_id));
  CHECK_THROWS_MATCHES(load_registry(stream_of({{.id = 7, .text = "a"}})), InternerError, Message(wrong_id));
  CHECK_THROWS_MATCHES(load_interner(stream_of({{.id = 1, .text = ""}})), InternerError,
                       Message("empty text in the stream"));
}

TEST_CASE("a registry loads only with the hash that saved it", "[stable][serialization]") {
  const auto length = [](std::string_view text) { return static_cast<std::uint32_t>(text.size()); };
  StableRegistry registry(length);
  const Symbol id = registry.add("player");
  const std::string data = saved(registry);

  std::istringstream same(data);
  CHECK(StableRegistry::load(same, length).find("player") == id);
  std::istringstream other(data);
  CHECK_THROWS_AS(StableRegistry::load(other), InternerError);
}

TEST_CASE("the hash value 0 survives a save and a load", "[stable][serialization]") {
  const auto zero = [](std::string_view /*text*/) { return std::uint32_t{0}; };
  StableRegistry registry(zero);
  registry.add("only");
  std::istringstream in(saved(registry));
  CHECK(StableRegistry::load(in, zero).view(Symbol{1}) == "only");
}

TEST_CASE("an empty hash function is rejected", "[stable]") {
  CHECK_THROWS_AS(StableRegistry(StableRegistry::HashFunction{}), InternerError);
}

TEST_CASE("max_bytes of load is the limit of the loaded interner", "[serialization]") {
  Interner names;
  names.intern("12345");
  names.intern("67890");
  const std::string data = saved(names);

  std::istringstream too_small(data);
  CHECK_THROWS_MATCHES(Interner::load(too_small, 9), InternerError, Message("the stream exceeds the memory limit"));

  std::istringstream exact(data);
  Interner loaded = Interner::load(exact, 10);
  CHECK(loaded.stats().count == 2);
  CHECK(loaded.stats().bytes == 10);
  CHECK(loaded.stats().saved_bytes == 0);
  CHECK_THROWS_MATCHES(loaded.intern("x"), InternerError, Message("limit exceeded"));

  std::istringstream concurrent(data);
  CHECK_THROWS_AS(ConcurrentInterner::load(concurrent, 9), InternerError);
  std::istringstream registry(data);
  CHECK_THROWS_AS(StableRegistry::load(registry, stable_id32, 4), InternerError);
}

TEST_CASE("a text of 17 MiB survives a save and a load", "[serialization]") {
  const std::string text(std::size_t{17} * 1024 * 1024, 'x');
  Interner names;
  const Symbol id = names.intern(text);
  const Interner loaded = load_interner(saved(names));
  CHECK(loaded.find(text) == id);
}

TEST_CASE("a loaded interner continues the ids", "[serialization]") {
  Interner names;
  names.intern("a");
  names.intern("b");
  Interner loaded = load_interner(saved(names));
  CHECK(loaded.intern("a") == Symbol{1});
  CHECK(loaded.intern("c") == Symbol{3});
}

TEST_CASE("save reports a stream that fails", "[serialization]") {
  std::ostringstream out;
  out.setstate(std::ios::badbit);
  CHECK_THROWS_MATCHES(Interner().save(out), InternerError, Message("failed to write the data"));
}

TEST_CASE("stable_id of player is a constant", "[stable]") {
  STATIC_REQUIRE(stable_id("player") == 0x4580fab03b7eb9c0ULL);
}
