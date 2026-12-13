#include "installs/installed_build.h"

#include <cerrno>
#include <cstdio>
#if defined(_WIN32)
#include <sys/stat.h>
#include <sys/types.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <utility>
#include <vector>

namespace playden::installs {
namespace {

constexpr int kMaxDepth = 16;

// A strict, bounded JSON reader that validates a whole document and keeps only the members of
// one object. No allocation beyond the member list; no exceptions.
class Reader {
 public:
  struct Member {
    std::string_view key;
    std::string_view value;  // the exact text of the value
  };

  explicit Reader(std::string_view text) : text_(text) {}

  // Parses `text` as one JSON object (surrounding whitespace allowed), validating nested values.
  bool ParseObject(std::vector<Member>* members) {
    SkipSpace();
    if (!Object(members, 0)) return false;
    SkipSpace();
    return position_ == text_.size();
  }

 private:
  void SkipSpace() {
    while (position_ < text_.size() &&
           (text_[position_] == ' ' || text_[position_] == '\t' || text_[position_] == '\n' || text_[position_] == '\r'))
      ++position_;
  }
  bool Take(char c) {
    if (position_ < text_.size() && text_[position_] == c) { ++position_; return true; }
    return false;
  }
  bool Object(std::vector<Member>* members, int depth) {
    if (depth > kMaxDepth || !Take('{')) return false;
    SkipSpace();
    if (Take('}')) return true;
    for (;;) {
      SkipSpace();
      std::string_view key;
      if (!String(&key)) return false;
      // An escaped key could spell another key; treat it as malformed rather than guess.
      if (key.find('\\') != std::string_view::npos) return false;
      SkipSpace();
      if (!Take(':')) return false;
      SkipSpace();
      const std::size_t start = position_;
      if (!Value(depth + 1)) return false;
      if (members) members->push_back({key, text_.substr(start, position_ - start)});
      SkipSpace();
      if (Take(',')) continue;
      return Take('}');
    }
  }
  bool Array(int depth) {
    if (depth > kMaxDepth || !Take('[')) return false;
    SkipSpace();
    if (Take(']')) return true;
    for (;;) {
      SkipSpace();
      if (!Value(depth + 1)) return false;
      SkipSpace();
      if (Take(',')) continue;
      return Take(']');
    }
  }
  // Returns the text between the quotes (escapes validated but not decoded).
  bool String(std::string_view* out) {
    if (!Take('"')) return false;
    const std::size_t start = position_;
    while (position_ < text_.size()) {
      const unsigned char c = static_cast<unsigned char>(text_[position_]);
      if (c == '"') {
        if (out) *out = text_.substr(start, position_ - start);
        ++position_;
        return true;
      }
      if (c < 0x20) return false;
      if (c == '\\') {
        ++position_;
        if (position_ >= text_.size()) return false;
        const char e = text_[position_];
        if (e == 'u') {
          for (int i = 0; i < 4; ++i) {
            ++position_;
            if (position_ >= text_.size()) return false;
            const char h = text_[position_];
            if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F'))) return false;
          }
        } else if (std::string_view("\"\\/bfnrt").find(e) == std::string_view::npos) {
          return false;
        }
      }
      ++position_;
    }
    return false;
  }
  bool Number() {
    Take('-');
    if (Take('0')) {
    } else {
      if (position_ >= text_.size() || text_[position_] < '1' || text_[position_] > '9') return false;
      while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
    }
    if (Take('.')) {
      if (position_ >= text_.size() || text_[position_] < '0' || text_[position_] > '9') return false;
      while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
    }
    if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E')) {
      ++position_;
      if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-')) ++position_;
      if (position_ >= text_.size() || text_[position_] < '0' || text_[position_] > '9') return false;
      while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
    }
    return true;
  }
  bool Literal(std::string_view word) {
    if (text_.substr(position_, word.size()) != word) return false;
    position_ += word.size();
    return true;
  }
  bool Value(int depth) {
    if (position_ >= text_.size()) return false;
    switch (text_[position_]) {
      case '{': return Object(nullptr, depth);
      case '[': return Array(depth);
      case '"': return String(nullptr);
      case 't': return Literal("true");
      case 'f': return Literal("false");
      case 'n': return Literal("null");
      default: return Number();
    }
  }

  std::string_view text_;
  std::size_t position_ = 0;
};

const Reader::Member* Only(const std::vector<Reader::Member>& members, std::string_view key, bool* duplicated) {
  const Reader::Member* found = nullptr;
  for (const auto& member : members) {
    if (member.key != key) continue;
    if (found) *duplicated = true;
    found = &member;
  }
  return found;
}

// A plain decimal integer token that fits uint32; no sign, fraction, exponent or leading zero.
std::optional<std::uint32_t> Uint32(std::string_view text) {
  if (text.empty() || text.size() > 10 || (text.size() > 1 && text[0] == '0')) return std::nullopt;
  std::uint64_t value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return std::nullopt;
    value = value * 10 + static_cast<std::uint64_t>(c - '0');
  }
  if (value > 0xffffffffull) return std::nullopt;
  return static_cast<std::uint32_t>(value);
}

// A quoted string member without escapes; its content.
std::optional<std::string_view> PlainString(std::string_view value) {
  if (value.size() < 2 || value.front() != '"' || value.back() != '"') return std::nullopt;
  value = value.substr(1, value.size() - 2);
  if (value.find('\\') != std::string_view::npos || value.find('"') != std::string_view::npos) return std::nullopt;
  return value;
}

}  // namespace

std::optional<InstalledBuild> ParseInstalledBuild(std::string_view record, std::uint32_t steam_app) {
  if (steam_app == 0 || record.empty() || record.size() > kMaxInstallRecordBytes) return std::nullopt;
  std::vector<Reader::Member> top;
  if (!Reader(record).ParseObject(&top)) return std::nullopt;
  bool duplicated = false;
  if (Only(top, "store", &duplicated)) return std::nullopt;  // another store's record: no Steam build
  const auto* app = Only(top, "app_id", &duplicated);
  const auto* build = Only(top, "build", &duplicated);
  if (duplicated || !app || !build) return std::nullopt;
  const auto record_app = Uint32(app->value);
  if (!record_app || *record_app != steam_app) return std::nullopt;

  std::vector<Reader::Member> fields;
  if (!Reader(build->value).ParseObject(&fields) || fields.size() != 3) return std::nullopt;
  const auto* build_app = Only(fields, "app_id", &duplicated);
  const auto* branch = Only(fields, "branch", &duplicated);
  const auto* build_id = Only(fields, "build_id", &duplicated);
  if (duplicated || !build_app || !branch || !build_id) return std::nullopt;
  const auto number = Uint32(build_app->value);
  const auto branch_text = PlainString(branch->value);
  const auto id_text = PlainString(build_id->value);
  if (!number || *number != steam_app || !branch_text || !id_text) return std::nullopt;
  InstalledBuild result{*number, std::string(*branch_text), std::string(*id_text)};
  if (!ValidInstalledBuild(result)) return std::nullopt;
  return result;
}

std::optional<InstalledBuild> ReadInstalledBuild(const std::string& path, std::uint32_t steam_app) {
  // Only a regular file is read: opening a FIFO for reading blocks until a writer appears, and a device
  // such as /dev/zero would never end. POSIX opens non-blocking and checks the opened file; elsewhere the
  // path is checked first.
  std::string text(kMaxInstallRecordBytes + 1, '\0');
  std::size_t read = 0;
#if defined(_WIN32)
  struct _stat64 info {};
  if (_stat64(path.c_str(), &info) != 0 || (info.st_mode & _S_IFMT) != _S_IFREG) return std::nullopt;
  std::FILE* file = std::fopen(path.c_str(), "rb");
  if (!file) return std::nullopt;
  read = std::fread(&text[0], 1, text.size(), file);
  const bool failed = std::ferror(file) != 0;
  std::fclose(file);
  if (failed) return std::nullopt;
#else
  const int descriptor = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (descriptor < 0) return std::nullopt;
  struct stat info {};
  if (::fstat(descriptor, &info) != 0 || !S_ISREG(info.st_mode)) {
    ::close(descriptor);
    return std::nullopt;
  }
  bool failed = false;
  while (read < text.size()) {
    const ssize_t got = ::read(descriptor, &text[read], text.size() - read);
    if (got < 0) {
      if (errno == EINTR) continue;
      failed = true;
      break;
    }
    if (got == 0) break;
    read += static_cast<std::size_t>(got);
  }
  ::close(descriptor);
  if (failed) return std::nullopt;
#endif
  if (read == 0 || read > kMaxInstallRecordBytes) return std::nullopt;
  text.resize(read);
  return ParseInstalledBuild(text, steam_app);
}

}  // namespace playden::installs
