// The examples of README.md, with checks in place of the output.
#include <catch2/catch_test_macros.hpp>

#include <sstream>

#include "trysac/string_interner/interner.hpp"

TEST_CASE("the first README example runs as written", "[readme]") {
  trysac::string_interner::Interner names;
  const auto a = names.intern("player");
  const auto b = names.intern("player");
  std::ostringstream out;
  out << (a == b) << " " << names.view(a) << '\n';
  CHECK(out.str() == "1 player\n");
}

TEST_CASE("the README example of saved ids runs as written", "[readme]") {
  using trysac::string_interner::StableRegistry;

  StableRegistry registry;
  const auto player = registry.add("player");

  std::stringstream file;
  registry.save(file);
  const StableRegistry loaded = StableRegistry::load(file);
  CHECK(loaded.view(player) == "player");
}
