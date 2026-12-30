# Architecture

## Overview

`string-interner` interns strings into 32-bit identifiers. It provides three main classes:

- `Interner` – sequential IDs, no hash collisions.
- `StableRegistry` – stable IDs via FNV-1a 32-bit hash, with collision detection.
- `ConcurrentInterner` – thread-safe wrapper around `Interner`.

## Data structures

### Storage of string data

Interned strings are stored in `std::deque<std::string>`. This container guarantees that references to existing elements are not invalidated when new elements are appended. Consequently, `std::string_view` objects returned by `view()` remain valid even after many insertions (verified by a test with 100,000 additions).

### Mapping

`Interner` and `StableRegistry` share one table class in `src/interner.cpp`. It holds the texts, the counters, the save and load code and two hash maps:

- `text_to_symbol`: maps `std::string_view` (pointing into the deque) to `Symbol`.
- `symbol_to_text`: maps `Symbol` to `std::string_view`.

The keys are `std::string_view` and `Symbol`, hashed with `std::hash<std::string_view>` and `SymbolHash`, so a lookup does not copy the text.

### Symbol encoding

- `Symbol` is a 32-bit unsigned integer.
- ID `0` is reserved for the empty string. It is not inserted into the maps; `view(Symbol{})` returns an empty `std::string_view`, and `find("")` returns `Symbol{}`.
- `Interner` assigns IDs sequentially starting from `1`.
- `StableRegistry` uses the 32-bit FNV-1a hash (`stable_id32`) as the ID. If the hash happens to be `0`, it is remapped to `1` to avoid conflict with the empty string.

## Stable IDs

`stable_id` is a 64-bit FNV-1a hash provided for external persistent identifiers; it does not fit in `Symbol`. The `StableRegistry` uses the 32-bit variant `stable_id32` to keep `Symbol` 4 bytes while remaining deterministic across runs.

Collision handling: when `StableRegistry::add` encounters a different text with the same ID, it throws `HashCollision` containing both texts.

## Concurrency

`ConcurrentInterner` wraps an `Interner` with a `std::shared_mutex`:

- `intern` acquires a unique lock.
- `find`, `view`, `stats` and `save` acquire a shared lock, so multiple readers do not block each other.

Because string data resides in a `std::deque`, `view` does not require an exclusive lock; the returned `std::string_view` remains valid even if another thread later inserts a new string.

## Serialization

Binary format:

| Field | Size | Description |
|---|---|---|
| magic | 8 bytes | `"TRSINT01"` |
| version | 4 bytes | little-endian `1` |
| count | 4 bytes | number of non-empty entries |
| for each entry: id | 4 bytes | symbol ID (non-zero) |
| string length | 4 bytes | length in bytes |
| string bytes | variable | raw bytes |
| checksum | 8 bytes | `stable_id` of all the bytes before it |

All numbers are little-endian. Entries are in increasing order of ID.

`load` accepts at most `max_bytes` bytes of text, 64 MiB by default. Bad magic, unsupported version, truncated data, duplicate texts, IDs that the library would not give, empty strings and a wrong checksum throw `InternerError`.

## Tests

- `interner_test.cpp` covers all acceptance criteria.
- `model_check_test.cpp` is a property test comparing 100,000 random operations against a `std::unordered_map` model.
- `load_test.cpp` builds streams from the table above, without the library, and checks what `load` accepts and rejects.
- `concurrent_view_test.cpp`, `readme_example_test.cpp` and `timing_test.cpp` cover readers during writes, the README examples and the timing comparison.
- Tests are deterministic: a fixed RNG seed is used in the model check, and concurrency tests use a fixed workload.
