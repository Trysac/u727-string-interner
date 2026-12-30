#include "trysac/string_interner/interner.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <istream>
#include <iterator>
#include <limits>
#include <mutex>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace trysac::string_interner {

namespace {

constexpr std::string_view kMagic = "TRSINT01";
constexpr std::uint32_t kVersion = 1;

std::string truncate_for_error(std::string_view text) {
  constexpr std::size_t kMaxChars = 80;
  if (text.size() <= kMaxChars) {
    return std::string(text);
  }
  return std::string(text.substr(0, kMaxChars)) + "...";
}

// Continues the hash of `stable_id` over more bytes; the hash of no bytes is `stable_id("")`.
std::uint64_t extend_hash(std::uint64_t hash, std::string_view bytes) {
  constexpr std::uint64_t kPrime = 1099511628211ULL;
  for (const unsigned char c : bytes) {
    hash = (hash ^ c) * kPrime;
  }
  return hash;
}

// Writes little-endian numbers and bytes, and hashes all of them for the checksum.
class Writer {
 public:
  explicit Writer(std::ostream& out) : out_(&out) {}

  void bytes(std::string_view data) {
    out_->write(data.data(), static_cast<std::streamsize>(data.size()));
    hash_ = extend_hash(hash_, data);
  }

  template <std::size_t Size>
  void number(std::uint64_t value) {
    std::array<char, Size> buffer{};
    for (std::size_t i = 0; i < Size; ++i) {
      buffer.at(i) = static_cast<char>((value >> (8U * i)) & 0xffU);
    }
    bytes(std::string_view(buffer.data(), buffer.size()));
  }

  void finish() {
    number<8>(hash_);
    if (!*out_) {
      throw InternerError("failed to write the data");
    }
  }

 private:
  std::ostream* out_;
  std::uint64_t hash_ = stable_id("");
};

// The counterpart of `Writer`. A size from the stream allocates memory only as its bytes arrive.
class Reader {
 public:
  explicit Reader(std::istream& in) : in_(&in) {}

  std::string bytes(std::size_t size) {
    constexpr std::size_t kChunk = 65536;
    std::string result;
    while (result.size() < size) {
      const std::size_t start = result.size();
      const std::size_t chunk = std::min(size - start, kChunk);
      result.resize(start + chunk);
      in_->read(std::next(result.data(), static_cast<std::ptrdiff_t>(start)), static_cast<std::streamsize>(chunk));
      if (!*in_) {
        throw InternerError("truncated stream");
      }
    }
    hash_ = extend_hash(hash_, result);
    return result;
  }

  template <std::size_t Size>
  std::uint64_t number() {
    const std::string raw = bytes(Size);
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < Size; ++i) {
      value |= static_cast<std::uint64_t>(static_cast<unsigned char>(raw.at(i))) << (8U * i);
    }
    return value;
  }

  void finish() {
    const std::uint64_t expected = hash_;
    if (number<8>() != expected) {
      throw InternerError("the checksum does not match");
    }
  }

 private:
  std::istream* in_;
  std::uint64_t hash_ = stable_id("");
};

// The texts, the two indexes and the counters that both kinds of interner share.
class TextTable {
 public:
  [[nodiscard]] std::optional<Symbol> find(std::string_view text) const {
    if (text.empty()) {
      return Symbol{};
    }
    const auto it = text_to_symbol_.find(text);
    if (it == text_to_symbol_.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  [[nodiscard]] std::optional<std::string_view> text_of(Symbol symbol) const {
    if (symbol == Symbol{}) {
      return std::string_view{};
    }
    const auto it = symbol_to_text_.find(symbol);
    if (it == symbol_to_text_.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  [[nodiscard]] std::string_view view(Symbol symbol) const {
    const auto text = text_of(symbol);
    if (!text.has_value()) {
      throw InternerError("unknown symbol");
    }
    return *text;
  }

  // Adds a text and a symbol that are not in the table. If memory runs out the table does not change.
  void insert(Symbol symbol, std::string_view text) {
    storage_.emplace_back(text);
    const std::string_view stored(storage_.back());
    try {
      symbol_to_text_.emplace(symbol, stored);
      text_to_symbol_.emplace(stored, symbol);
    } catch (...) {
      symbol_to_text_.erase(symbol);
      storage_.pop_back();
      throw;
    }
    unique_bytes_ += text.size();
  }

  void count_repeat(std::string_view text) { saved_bytes_ += text.size(); }

  [[nodiscard]] Stats stats() const {
    return Stats{.count = storage_.size(), .bytes = unique_bytes_, .saved_bytes = saved_bytes_};
  }

  void save(std::ostream& out) const {
    Writer writer(out);
    writer.bytes(kMagic);
    writer.number<4>(kVersion);
    writer.number<4>(storage_.size());

    std::vector<std::pair<Symbol, std::string_view>> entries(symbol_to_text_.begin(), symbol_to_text_.end());
    std::ranges::sort(entries, {}, [](const auto& entry) { return entry.first.id(); });
    for (const auto& [symbol, text] : entries) {
      if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw InternerError("a text is too long to save");
      }
      writer.number<4>(symbol.id());
      writer.number<4>(text.size());
      writer.bytes(text);
    }
    writer.finish();
  }

  // Reads what `save` wrote. `id_of(position, text)` gives the only symbol that an entry can have.
  template <typename IdOf>
  static TextTable load(std::istream& in, std::size_t max_bytes, const IdOf& id_of) {
    Reader reader(in);
    if (reader.bytes(kMagic.size()) != kMagic) {
      throw InternerError("bad magic");
    }
    if (reader.number<4>() != kVersion) {
      throw InternerError("unsupported version");
    }
    const std::uint64_t count = reader.number<4>();

    TextTable table;
    for (std::uint64_t position = 0; position < count; ++position) {
      const Symbol symbol{static_cast<Symbol::id_type>(reader.number<4>())};
      const std::uint64_t size = reader.number<4>();
      if (size == 0) {
        throw InternerError("empty text in the stream");
      }
      if (size > max_bytes - table.unique_bytes_) {
        throw InternerError("the stream exceeds the memory limit");
      }
      const std::string text = reader.bytes(static_cast<std::size_t>(size));
      if (symbol != id_of(position, text)) {
        throw InternerError("a stored id does not belong to its text");
      }
      if (table.find(text).has_value() || table.text_of(symbol).has_value()) {
        throw InternerError("duplicate entry in the stream");
      }
      table.insert(symbol, text);
    }
    reader.finish();
    return table;
  }

 private:
  // A deque never moves its elements when it grows, so the views stay valid.
  std::deque<std::string> storage_;
  std::unordered_map<std::string_view, Symbol> text_to_symbol_;
  std::unordered_map<Symbol, std::string_view, SymbolHash> symbol_to_text_;
  std::size_t unique_bytes_ = 0;
  std::size_t saved_bytes_ = 0;
};

// The id of the text at `position`, counted from 0, when ids are sequential.
Symbol sequential_id(std::uint64_t position) { return Symbol{static_cast<Symbol::id_type>(position + 1)}; }

Symbol hashed_id(const StableRegistry::HashFunction& hash, std::string_view text) {
  // 0 is reserved for the empty string.
  return Symbol{std::max<std::uint32_t>(hash(text), 1)};
}

}  // namespace

HashCollision::HashCollision(std::string_view first, std::string_view second)
    : InternerError("hash collision between '" + truncate_for_error(first) + "' and '" + truncate_for_error(second) +
                    "'"),
      first_(first),
      second_(second) {}

// -----------------------------------------------------------------------------
// Interner
// -----------------------------------------------------------------------------

class Interner::Impl {
 public:
  explicit Impl(std::size_t max_bytes, TextTable table = {}) : max_bytes_(max_bytes), table_(std::move(table)) {}

  [[nodiscard]] const TextTable& table() const { return table_; }

  Symbol intern(std::string_view text) {
    if (const auto known = table_.find(text); known.has_value()) {
      table_.count_repeat(text);
      return *known;
    }
    const Stats stats = table_.stats();
    if (text.size() > max_bytes_ - stats.bytes) {
      throw InternerError("limit exceeded");
    }
    if (stats.count >= std::numeric_limits<Symbol::id_type>::max()) {
      throw InternerError("id space exhausted");
    }
    const Symbol symbol = sequential_id(stats.count);
    table_.insert(symbol, text);
    return symbol;
  }

 private:
  std::size_t max_bytes_;
  TextTable table_;
};

Interner::Interner(std::size_t max_bytes) : impl_(std::make_unique<Impl>(max_bytes)) {}
Interner::~Interner() = default;
Interner::Interner(Interner&&) noexcept = default;
Interner& Interner::operator=(Interner&&) noexcept = default;

Symbol Interner::intern(std::string_view text) { return impl_->intern(text); }
std::optional<Symbol> Interner::find(std::string_view text) const noexcept { return impl_->table().find(text); }
std::string_view Interner::view(Symbol symbol) const { return impl_->table().view(symbol); }
Stats Interner::stats() const noexcept { return impl_->table().stats(); }
void Interner::save(std::ostream& out) const { impl_->table().save(out); }
Interner Interner::load(std::istream& in, std::size_t max_bytes) {
  Interner result(max_bytes);
  result.impl_ = std::make_unique<Impl>(
      max_bytes, TextTable::load(in, max_bytes, [](std::uint64_t position, std::string_view /*text*/) {
        return sequential_id(position);
      }));
  return result;
}

// -----------------------------------------------------------------------------
// StableRegistry
// -----------------------------------------------------------------------------

class StableRegistry::Impl {
 public:
  explicit Impl(HashFunction hash) : hash_(std::move(hash)) {
    if (!hash_) {
      throw InternerError("the hash function is empty");
    }
  }

  [[nodiscard]] const TextTable& table() const { return table_; }

  void load(std::istream& in, std::size_t max_bytes) {
    table_ = TextTable::load(
        in, max_bytes, [this](std::uint64_t /*position*/, std::string_view text) { return hashed_id(hash_, text); });
  }

  Symbol add(std::string_view text) {
    if (const auto known = table_.find(text); known.has_value()) {
      table_.count_repeat(text);
      return *known;
    }
    const Symbol symbol = hashed_id(hash_, text);
    if (const auto other = table_.text_of(symbol); other.has_value()) {
      throw HashCollision(*other, text);
    }
    table_.insert(symbol, text);
    return symbol;
  }

 private:
  HashFunction hash_;
  TextTable table_;
};

StableRegistry::StableRegistry(HashFunction hash) : impl_(std::make_unique<Impl>(std::move(hash))) {}
StableRegistry::~StableRegistry() = default;
StableRegistry::StableRegistry(StableRegistry&&) noexcept = default;
StableRegistry& StableRegistry::operator=(StableRegistry&&) noexcept = default;

Symbol StableRegistry::add(std::string_view text) { return impl_->add(text); }
std::optional<Symbol> StableRegistry::find(std::string_view text) const noexcept { return impl_->table().find(text); }
std::string_view StableRegistry::view(Symbol symbol) const { return impl_->table().view(symbol); }
Stats StableRegistry::stats() const noexcept { return impl_->table().stats(); }
void StableRegistry::save(std::ostream& out) const { impl_->table().save(out); }
StableRegistry StableRegistry::load(std::istream& in, HashFunction hash, std::size_t max_bytes) {
  StableRegistry result(std::move(hash));
  result.impl_->load(in, max_bytes);
  return result;
}

// -----------------------------------------------------------------------------
// ConcurrentInterner
// -----------------------------------------------------------------------------

ConcurrentInterner::ConcurrentInterner(std::size_t max_bytes) : interner_(max_bytes) {}
ConcurrentInterner::~ConcurrentInterner() = default;
ConcurrentInterner::ConcurrentInterner(ConcurrentInterner&& other) noexcept : interner_(std::move(other.interner_)) {}
ConcurrentInterner& ConcurrentInterner::operator=(ConcurrentInterner&& other) noexcept {
  interner_ = std::move(other.interner_);
  return *this;
}

Symbol ConcurrentInterner::intern(std::string_view text) {
  const std::unique_lock lock(mutex_);
  return interner_.intern(text);
}

std::optional<Symbol> ConcurrentInterner::find(std::string_view text) const {
  const std::shared_lock lock(mutex_);
  return interner_.find(text);
}

std::string_view ConcurrentInterner::view(Symbol symbol) const {
  const std::shared_lock lock(mutex_);
  return interner_.view(symbol);
}

Stats ConcurrentInterner::stats() const {
  const std::shared_lock lock(mutex_);
  return interner_.stats();
}

void ConcurrentInterner::save(std::ostream& out) const {
  const std::shared_lock lock(mutex_);
  interner_.save(out);
}

ConcurrentInterner ConcurrentInterner::load(std::istream& in, std::size_t max_bytes) {
  ConcurrentInterner result(max_bytes);
  result.interner_ = Interner::load(in, max_bytes);
  return result;
}

}  // namespace trysac::string_interner
