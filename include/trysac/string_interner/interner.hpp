#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace trysac::string_interner {

/// Base class for all errors thrown by the string interner library.
class InternerError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;

  /// Machine-readable error code.
  /// @return a short stable error code string
  [[nodiscard]] virtual const char* code() const noexcept { return "interner_error"; }
};

/// Raised when two different texts map to the same stable ID.
class HashCollision final : public InternerError {
 public:
  /// Creates the error with the two colliding texts.
  /// @param first the text already stored under the ID
  /// @param second the new text that produced the same ID
  HashCollision(std::string_view first, std::string_view second);

  /// The first text involved in the collision.
  /// @return the stored text
  [[nodiscard]] const std::string& first_text() const noexcept { return first_; }

  /// The second text involved in the collision.
  /// @return the colliding text
  [[nodiscard]] const std::string& second_text() const noexcept { return second_; }

  /// Machine-readable error code.
  /// @return the literal `"hash_collision"`
  [[nodiscard]] const char* code() const noexcept override { return "hash_collision"; }

 private:
  std::string first_;
  std::string second_;
};

/// A 32-bit identifier for an interned string.
class Symbol {
 public:
  /// Unsigned integer type used for symbol IDs.
  using id_type = std::uint32_t;

  /// Creates the empty-string symbol (`id() == 0`).
  constexpr Symbol() noexcept = default;

  /// Creates a symbol from a raw ID.
  /// @param id the raw 32-bit identifier
  explicit constexpr Symbol(id_type id) noexcept : id_(id) {}

  /// Returns the raw 32-bit ID.
  /// @return the raw identifier value
  [[nodiscard]] constexpr id_type id() const noexcept { return id_; }

  /// Compares two symbols for equality.
  /// @param lhs left-hand symbol
  /// @param rhs right-hand symbol
  /// @return true if both symbol IDs are equal
  friend constexpr bool operator==(Symbol lhs, Symbol rhs) noexcept = default;

  /// Compares two symbols for inequality.
  /// @param lhs left-hand symbol
  /// @param rhs right-hand symbol
  /// @return true if the symbol IDs differ
  friend constexpr bool operator!=(Symbol lhs, Symbol rhs) noexcept = default;

 private:
  id_type id_ = 0;
};

/// Hash functor for `Symbol`.
struct SymbolHash {
  /// Hashes a symbol.
  /// @param symbol the symbol to hash
  /// @return a hash value derived from the symbol ID
  [[nodiscard]] std::size_t operator()(Symbol symbol) const noexcept { return std::hash<std::uint32_t>{}(symbol.id()); }
};

/// Computes the 64-bit FNV-1a hash of `text`. This is a stable, deterministic value usable
/// for persistent external IDs, not the 32-bit ID stored in `Symbol`.
/// @param text the text to hash
/// @return the 64-bit FNV-1a hash value
constexpr std::uint64_t stable_id(std::string_view text) noexcept {
  std::uint64_t hash = 14695981039346656037ULL;
  constexpr std::uint64_t prime = 1099511628211ULL;
  for (const unsigned char c : text) {
    hash ^= static_cast<std::uint64_t>(c);
    hash *= prime;
  }
  return hash;
}

/// Computes the 32-bit FNV-1a hash of `text`, used as the default hash for `StableRegistry`.
/// @param text the text to hash
/// @return the 32-bit FNV-1a hash value
constexpr std::uint32_t stable_id32(std::string_view text) noexcept {
  std::uint32_t hash = 2166136261U;
  constexpr std::uint32_t prime = 16777619U;
  for (const unsigned char c : text) {
    hash ^= static_cast<std::uint32_t>(c);
    hash *= prime;
  }
  return hash;
}

/// Runtime statistics of an interner.
struct Stats {
  std::size_t count = 0;        ///< Number of unique non-empty interned strings.
  std::size_t bytes = 0;        ///< Total bytes of unique non-empty strings.
  std::size_t saved_bytes = 0;  ///< Bytes saved by not duplicating strings across `intern` calls.
};

/// Interns strings into sequential 32-bit IDs. IDs are assigned consecutively starting at 1;
/// `Symbol{}` always represents the empty string and is not inserted into any map.
class Interner {
 public:
  /// Default maximum number of unique bytes stored before `intern` throws.
  static constexpr std::size_t default_max_bytes = std::size_t{64} * 1024 * 1024;

  /// Creates an interner that refuses to store more than `max_bytes` bytes of unique non-empty data.
  /// @param max_bytes the maximum total size in bytes of unique non-empty texts
  explicit Interner(std::size_t max_bytes = default_max_bytes);

  /// Releases all interned storage.
  ~Interner();

  /// Moves an interner. Views stay valid and belong to the new interner. The source can only be destroyed or assigned
  /// to.
  /// @param other the interner to move from
  Interner(Interner&& other) noexcept;

  /// Move-assigns an interner.
  /// @param other the interner to move from
  /// @return a reference to this interner
  Interner& operator=(Interner&& other) noexcept;
  Interner(const Interner&) = delete;
  Interner& operator=(const Interner&) = delete;

  /// Returns the canonical symbol for `text`, interning it if necessary.
  /// @param text the text to intern
  /// @return the symbol for `text`
  /// @throws InternerError if the memory limit would be exceeded or the ID space is exhausted.
  Symbol intern(std::string_view text);

  /// Looks up `text` without inserting it.
  /// @param text the text to look up
  /// @return the symbol for `text`, or `std::nullopt` if not present
  [[nodiscard]] std::optional<Symbol> find(std::string_view text) const noexcept;

  /// Returns the original text associated with `symbol`.
  /// @param symbol the symbol to resolve
  /// @return a stable view of the text associated with `symbol`
  /// @throws InternerError if `symbol` is unknown.
  [[nodiscard]] std::string_view view(Symbol symbol) const;

  /// Returns current statistics.
  /// @return the current statistics snapshot
  [[nodiscard]] Stats stats() const noexcept;

  /// Serializes all non-empty entries to `out`. The format is versioned, platform-independent and ends with a checksum.
  /// @param out the stream to write the serialized data to, open in binary mode
  /// @throws InternerError on I/O errors, or if one text has 4 GiB or more.
  void save(std::ostream& out) const;

  /// Deserializes an interner from `in`; the result is a new `Interner` with the same IDs. `saved_bytes` starts at 0.
  /// @param in the stream to read the serialized data from, open in binary mode
  /// @param max_bytes the limit of the new interner; data with more bytes of text is rejected
  /// @return the deserialized interner
  /// @throws InternerError on malformed or damaged data, or if it exceeds `max_bytes`.
  static Interner load(std::istream& in, std::size_t max_bytes = default_max_bytes);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

/// Interns strings using a caller-supplied 32-bit hash function. The default is the stable
/// FNV-1a 32-bit hash (`stable_id32`), so IDs remain identical across runs on any platform.
class StableRegistry {
 public:
  /// Callable type mapping a text to its 32-bit stable ID.
  using HashFunction = std::function<std::uint32_t(std::string_view)>;

  /// Creates a registry using `hash` as its ID function.
  /// @param hash the hash function used to derive 32-bit IDs
  /// @throws InternerError if `hash` is empty.
  explicit StableRegistry(HashFunction hash = stable_id32);

  /// Releases all stored entries.
  ~StableRegistry();

  /// Moves a registry. Views stay valid and belong to the new registry. The source can only be destroyed or assigned
  /// to.
  /// @param other the registry to move from
  StableRegistry(StableRegistry&& other) noexcept;

  /// Move-assigns a registry.
  /// @param other the registry to move from
  /// @return a reference to this registry
  StableRegistry& operator=(StableRegistry&& other) noexcept;
  StableRegistry(const StableRegistry&) = delete;
  StableRegistry& operator=(const StableRegistry&) = delete;

  /// Same as `intern`, but named `add` per the public API specification.
  /// @param text the text to add
  /// @return the stable symbol for `text`
  /// @throws HashCollision if two different texts produce the same hash value.
  Symbol add(std::string_view text);

  /// Looks up `text` without inserting it.
  /// @param text the text to look up
  /// @return the symbol for `text`, or `std::nullopt` if not present
  [[nodiscard]] std::optional<Symbol> find(std::string_view text) const noexcept;

  /// Returns the original text associated with `symbol`.
  /// @param symbol the symbol to resolve
  /// @return a stable view of the text associated with `symbol`
  /// @throws InternerError if `symbol` is unknown.
  [[nodiscard]] std::string_view view(Symbol symbol) const;

  /// Returns current statistics.
  /// @return the current statistics snapshot
  [[nodiscard]] Stats stats() const noexcept;

  /// Serializes all non-empty entries to `out`, in the format of `Interner::save`.
  /// @param out the stream to write the serialized data to, open in binary mode
  /// @throws InternerError on I/O errors, or if one text has 4 GiB or more.
  void save(std::ostream& out) const;

  /// Deserializes a registry from `in`, reusing `hash` as the ID function. `saved_bytes` starts at 0.
  /// @param in the stream to read the serialized data from, open in binary mode
  /// @param hash the hash function that gave the IDs; every stored ID is checked against it
  /// @param max_bytes data with more bytes of text than this is rejected; it does not limit `add`
  /// @return the deserialized registry
  /// @throws InternerError on malformed or damaged data, or if it exceeds `max_bytes`.
  static StableRegistry load(std::istream& in, HashFunction hash = stable_id32,
                             std::size_t max_bytes = Interner::default_max_bytes);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

/// Thread-safe wrapper around `Interner`. `intern` takes an exclusive lock; `find`, `view`,
/// `stats` and `save` take a shared lock, so concurrent readers do not block each other.
class ConcurrentInterner {
 public:
  /// Creates a thread-safe interner with the given byte limit.
  /// @param max_bytes the maximum total size in bytes of unique non-empty texts
  explicit ConcurrentInterner(std::size_t max_bytes = Interner::default_max_bytes);

  /// Releases all interned storage.
  ~ConcurrentInterner();

  /// Moves a concurrent interner. A move takes no lock: no other thread may use either object during it.
  /// Views stay valid and belong to the new interner. The source can only be destroyed or assigned to.
  /// @param other the interner to move from
  ConcurrentInterner(ConcurrentInterner&& other) noexcept;

  /// Move-assigns a concurrent interner. It takes no lock: no other thread may use either object during it.
  /// @param other the interner to move from
  /// @return a reference to this interner
  ConcurrentInterner& operator=(ConcurrentInterner&& other) noexcept;
  ConcurrentInterner(const ConcurrentInterner&) = delete;
  ConcurrentInterner& operator=(const ConcurrentInterner&) = delete;

  /// Returns the canonical symbol for `text`, interning it if necessary.
  /// @param text the text to intern
  /// @return the symbol for `text`
  /// @throws InternerError if the memory limit would be exceeded or the ID space is exhausted.
  Symbol intern(std::string_view text);

  /// Looks up `text` without inserting it.
  /// @param text the text to look up
  /// @return the symbol for `text`, or `std::nullopt` if not present
  [[nodiscard]] std::optional<Symbol> find(std::string_view text) const;

  /// Returns the original text associated with `symbol`.
  /// @param symbol the symbol to resolve
  /// @return a stable view of the text associated with `symbol`
  /// @throws InternerError if `symbol` is unknown.
  [[nodiscard]] std::string_view view(Symbol symbol) const;

  /// Returns current statistics.
  /// @return the current statistics snapshot
  [[nodiscard]] Stats stats() const;

  /// Serializes all non-empty entries to `out`, in the format of `Interner::save`.
  /// @param out the stream to write the serialized data to, open in binary mode
  /// @throws InternerError on I/O errors, or if one text has 4 GiB or more.
  void save(std::ostream& out) const;

  /// Deserializes a concurrent interner from `in`. `saved_bytes` starts at 0.
  /// @param in the stream to read the serialized data from, open in binary mode
  /// @param max_bytes the limit of the new interner; data with more bytes of text is rejected
  /// @return the deserialized interner
  /// @throws InternerError on malformed or damaged data, or if it exceeds `max_bytes`.
  static ConcurrentInterner load(std::istream& in, std::size_t max_bytes = Interner::default_max_bytes);

 private:
  mutable std::shared_mutex mutex_;
  Interner interner_;
};

}  // namespace trysac::string_interner

namespace std {
/// Specialization of `std::hash` for `Symbol`.
template <>
struct hash<trysac::string_interner::Symbol> {
  /// Hashes a symbol.
  /// @param symbol the symbol to hash
  /// @return a hash value derived from the symbol ID
  [[nodiscard]] std::size_t operator()(trysac::string_interner::Symbol symbol) const noexcept {
    return std::hash<std::uint32_t>{}(symbol.id());
  }
};
}  // namespace std
