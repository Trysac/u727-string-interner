# Project record

## Objective

Intern strings into 32-bit IDs with stable views, optional thread safety, and IDs that can be fixed across runs. The library avoids repeated comparison of long names and avoids IDs changing at each start.

## Scope

- In scope: the public API documented in [README.md](../README.md): `Interner`, `ConcurrentInterner`, `StableRegistry`, `Symbol`, `stable_id`, `stable_id32`, `HashCollision`, and `InternerError`; string interning, stable views, optional thread-safe access, deterministic FNV-1a IDs, collision detection, binary serialization, statistics, and the `Interner` byte limit.
- Out of scope: removing single strings, counting references, and changing letter case.
- No third-party dependencies; the library uses the C++20 standard library.

## Timeline

| Date | Event                                                 |
| ---- | ----------------------------------------------------- |
| 2026 | Repository created from the factory utility template. |

## Effort metrics

Only measured values are recorded; unmeasured values remain "pending measurement".

| Metric                  | Value               |
| ----------------------- | ------------------- |
| Tokens (input / output) | 1578036 / 98153     |
| Hours (human)           | pending measurement |
| Cost (USD)              | 0.1417              |
