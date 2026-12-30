# Testing

## Running

```sh
cmake -P scripts/check.cmake -- tests   # Catch2 tests under llvm-cov
cmake -P scripts/check.cmake            # every gate, as CI and the factory run it
```

## Policy

Tests exercise the public API and assert observable results, including exceptions and their messages. The model check uses a fixed LCG seed, and the concurrency test uses a fixed workload, so the tests are deterministic and need no network. Only the hidden timing comparison reads a clock, and it asserts no time.

## Tiers

All tests in the repository are local Catch2 tests. Catch2 tags select areas: `[interner]`, `[symbol]`, `[stable]`, `[serialization]`, `[concurrent]`, `[stats]`, `[model]`, `[readme]` and the hidden `[timing]`. There are no `[conformance]` tests and no CI-only tier in the repository.

## Layout

Tests live in `tests/` and are linked into one Catch2 executable:

- `tests/interner_test.cpp`
  - `[interner]`: equal text returns the same symbol; `view` addresses remain stable after 100,000 insertions; `find` returns `std::optional<Symbol>` and never inserts; embedded zero bytes and empty text work; unknown symbols throw and moves preserve entries.
  - `[symbol]`: `Symbol` is 4 bytes with equality, `SymbolHash`, `std::hash`, and default empty ID 0.
  - `[stable]`: `stable_id("a")` is constexpr and equals `0xaf63dc4c8601ec8c`; `StableRegistry` throws `HashCollision` with both texts and `code() == "hash_collision"`; long colliding texts are truncated in the message; default hash, `find`, `view`, `stats`, zero-hash remapping, save/load, and move operations.
  - `[stable][serialization]`: load rejects bad magic, unsupported version, entry count larger than the data, truncation, zero ID, empty text, excessive string length, and duplicate ID.
  - `[serialization]`: `Interner` save/load preserves IDs; damaged data and malformed entries throw `InternerError` for truncation, bad magic, unsupported version, count larger than the data, zero ID, empty text, excessive string length, and duplicate ID.
  - `[concurrent]`: eight threads intern the same 10,000 words and receive one ID per text; `find`, `stats`, save/load, and move operations.
  - `[stats]`: `count`, `bytes`, `saved_bytes`, and the `max_bytes` limit, including rejection without insertion.
- `tests/model_check_test.cpp`
  - `[model]`: 100,000 deterministic LCG-driven operations compare `intern`, `find`, and `view` against a `std::unordered_map` model, then check `stats().count`.
- `tests/load_test.cpp`: streams built byte by byte from the documented format; each flipped byte, each truncation, duplicate texts, wrong IDs, the hash function, `max_bytes` and long texts.
- `tests/concurrent_view_test.cpp`: four threads read while one adds texts.
- `tests/readme_example_test.cpp`: the README examples.
- `tests/timing_test.cpp`: prints the time to compare names and symbols; run the test executable with `[timing]`.

No fixtures directory is used by these tests.
