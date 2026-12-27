// rt::string_view: a string view of a library's own, as code written before
// std::string_view existed might have. Replay knows nothing about it: a
// recording writes it as a string, which it's made from as the program would
// make it, through its const char* constructor, and compared with its ==.

#pragma once

#include <cstddef>
#include <cstring>

namespace rt {

/** Characters it doesn't own: a pointer and a length. */
class string_view {
 public:
  string_view() = default;
  /** @param s A NUL-terminated string, which must outlive the view. */
  string_view(const char* s) : data_(s), size_(std::strlen(s)) {}  // NOLINT: converts implicitly, as intended
  /** @param s The characters. @param n How many. */
  string_view(const char* s, std::size_t n) : data_(s), size_(n) {}

  /** @return The first character. */
  const char* data() const { return data_; }
  /** @return How many characters. */
  std::size_t size() const { return size_; }

  bool operator==(const string_view& other) const {
    return size_ == other.size_ && std::memcmp(data_, other.data_, size_) == 0;
  }
  bool operator!=(const string_view& other) const { return !(*this == other); }

 private:
  const char* data_ = "";
  std::size_t size_ = 0;
};

}  // namespace rt
