# Security

## Threat model

Defended:

- `Interner` enforces its `max_bytes` limit on unique stored bytes: `intern` throws `InternerError("limit exceeded")` before storing a new text that would exceed the limit. Each `load` has a `max_bytes` parameter, 64 MiB by default, and rejects data with more bytes of text.
- `load` validates data before accepting it: magic `TRSINT01`, version 1, total bytes within the limit, non-empty strings, no duplicate text or ID, no truncated stream, and a checksum over every byte. `Interner` accepts only the IDs 1, 2, 3 and so on; `StableRegistry` accepts only the ID that its hash function gives for the text. Invalid data throws `InternerError`. A length or a count in the data allocates memory only as its bytes arrive.
- `HashCollision` error messages truncate each text to 80 characters plus `...`. The full texts remain available through `first_text()` and `second_text()`.
- `ConcurrentInterner` synchronizes access with `std::shared_mutex`: `find`, `view`, `stats` and `save` take a shared lock; `intern` takes an exclusive lock. Stored string data is kept in `std::deque<std::string>`, so a view remains valid while the interner is alive and new strings are inserted.

Not defended:

- Serialized data is not encrypted or authenticated. The checksum finds accidental damage; a party who can modify a file can compute it again and supply other valid entries.
- Stored strings are plaintext in memory and in serialized streams. They are not erased after use.
- `StableRegistry` uses 32-bit IDs, so collisions are possible. A collision throws `HashCollision`; the library provides no fallback. A custom `HashFunction` is trusted code and may be slow or return chosen values.
- `StableRegistry::add` has no `max_bytes` limit; only `load` caps the total bytes. A hash value of 0 is remapped to ID 1.
- `Interner` and `StableRegistry` are not thread-safe. Only `ConcurrentInterner` provides synchronization, and its move operations take no lock. A `std::string_view` returned by `view` is invalid after the interner is destroyed. After a move it stays valid and belongs to the new interner; the old one can only be destroyed or assigned to.
- Repeated `intern` or `add` calls for an already stored text do not allocate more string storage, but they still update the cumulative counters used for `Stats`.

## Best practices for users

- Do not use the library to store secrets unless plaintext in memory and in saved files is acceptable.
- Protect serialized files with external access controls; the format provides no encryption or signature.
- Use `ConcurrentInterner` when multiple threads access the same instance, and keep the interner alive while using any `std::string_view` returned by `view`.
- Handle `HashCollision` when using `StableRegistry`; use `Interner` if 32-bit stable IDs and the possibility of collision are not acceptable.
