# string-interner

A C++20 library that interns strings into 32-bit IDs. Comparing long names repeatedly is slow, and IDs that change at each start cannot be stored in files. This library assigns a `Symbol` to each distinct text, returns the original text through a stable `std::string_view`, and can serialize the mapping so IDs survive a restart.

## Features

- **32-bit IDs** – `Symbol` is a 4-byte value type with equality and `std::hash` support. `Symbol{}` represents the empty string.
- **Stable views** – `view(symbol)` returns a `std::string_view` backed by `std::deque<std::string>` storage, so the view remains valid while the interner is alive and more strings are inserted.
- **Sequential and fixed IDs** – `Interner` assigns sequential IDs starting at 1. `StableRegistry` uses the 32-bit FNV-1a hash (`stable_id32`) so IDs are deterministic across runs.
- **Optional thread safety** – `ConcurrentInterner` guards an `Interner` with `std::shared_mutex`; `intern` takes an exclusive lock and every other call shares one.
- **Serialization** – `save` and `load` preserve IDs. Malformed or damaged input throws `InternerError`; a checksum covers every byte.
- **Collision detection** – `StableRegistry` throws `HashCollision` when two different texts receive the same 32-bit ID.
- **Memory limit** – `Interner` accepts a `max_bytes` limit; `intern` throws `InternerError` when unique stored bytes would exceed it.

## Installation

This package is not published. Add the repository to your project and link the target:

```bash
git clone https://github.com/Trysac/u727-string-interner.git
```

```cmake
add_subdirectory(u727-string-interner)
target_link_libraries(your_target PRIVATE trysac::string_interner)
```

The library has no dependencies and needs a C++20 compiler. There is no `cmake --install` step.

## Usage

```cpp
#include <trysac/string_interner/interner.hpp>
#include <iostream>
int main() {
  trysac::string_interner::Interner names;
  const auto a = names.intern("player");
  const auto b = names.intern("player");
  std::cout << (a == b) << " " << names.view(a) << '\n';
}
```

For IDs that are the same in each run, use `StableRegistry`. A file that holds its data must be open in binary mode:

```cpp
#include <sstream>

#include <trysac/string_interner/interner.hpp>

int main() {
  using trysac::string_interner::StableRegistry;

  StableRegistry registry;
  const auto player = registry.add("player");

  std::stringstream file;
  registry.save(file);
  const StableRegistry loaded = StableRegistry::load(file);
  return loaded.view(player) == "player" ? 0 : 1;
}
```

For concurrent access, use `ConcurrentInterner`.

## API Overview

### `Symbol`

- 4-byte value type; default-constructed `Symbol{}` has `id() == 0` and represents the empty string.
- Supports `==`, `!=`, `SymbolHash`, and `std::hash<Symbol>`.

### `Interner`

- `Interner(std::size_t max_bytes = default_max_bytes)`; the default limit is 64 MiB.
- `intern(std::string_view) -> Symbol` returns the existing symbol or creates the next sequential ID. Empty text returns `Symbol{}` without storing bytes. Throws `InternerError("limit exceeded")` if unique bytes plus the new text length exceed `max_bytes`, and `InternerError("id space exhausted")` if the 32-bit ID space is exhausted.
- `find(std::string_view) -> std::optional<Symbol>` never inserts. Empty text returns `Symbol{}`.
- `view(Symbol) -> std::string_view` returns the stored text, returns an empty view for `Symbol{}`, and throws `InternerError("unknown symbol")` for unknown IDs.
- `stats() -> Stats` returns `count` (unique non-empty entries), `bytes` (unique text bytes), and `saved_bytes` (bytes of the texts that `intern` received again).
- `save(std::ostream&)` and `static load(std::istream&, std::size_t max_bytes = default_max_bytes)` use the binary format described in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). `max_bytes` is also the limit of the loaded interner: pass the limit that the saved one had. `load` rejects wrong IDs, duplicate texts, truncated data and a wrong checksum. `saved_bytes` starts at 0 after a load.
- After a move, views stay valid and belong to the new object; the old one can only be destroyed or assigned to.

### `StableRegistry`

- Constructor accepts a `HashFunction` (`std::function<std::uint32_t(std::string_view)>`); the default is `stable_id32`.
- `add(std::string_view) -> Symbol` returns `Symbol{}` for empty text. A hash of 0 is remapped to ID 1 to preserve 0 for the empty string. The same text returns the same ID; a different text with the same ID throws `HashCollision` with both texts.
- Same `find`, `view`, `stats` and `save` semantics as `Interner`. `load(std::istream&, HashFunction, std::size_t max_bytes)` needs the hash function that saved the data and checks each stored ID against it. `StableRegistry::add` has no `max_bytes` limit; `load` rejects more than `max_bytes`, 64 MiB by default.

### `ConcurrentInterner`

- Thread-safe wrapper around `Interner`. `intern` takes an exclusive lock; `find`, `view`, `stats` and `save` take a shared lock. A move takes no lock.
- The constructor and `load` accept a `max_bytes` limit, 64 MiB by default.

### `stable_id`

- `constexpr std::uint64_t stable_id(std::string_view)` computes the 64-bit FNV-1a hash. For `"a"` it returns `0xaf63dc4c8601ec8c`.
- `stable_id32` computes the 32-bit FNV-1a hash and is the default `StableRegistry` hash function.

### Errors

- `InternerError` is the base exception; `code()` returns `"interner_error"`.
- `HashCollision` derives from `InternerError`; `code()` returns `"hash_collision"`, `first_text()` and `second_text()` return the full colliding texts, and the exception message truncates each text to 80 characters plus `...` for display.
- See [docs/SECURITY.md](docs/SECURITY.md) for the threat model and limits.

## How to verify

```bash
cmake -P scripts/check.cmake
cmake -P scripts/check.cmake -- tests
```

The first command runs the repository quality gates, including tests and coverage. The second runs only the tests.

`tests/timing_test.cpp` compares the time to compare long names with the time to compare their symbols. It prints its numbers and asserts no time; run the test executable with the argument `[timing]` to see it. This README quotes no numbers.

## License

MIT
