// std-trust: builtin
#include <regex>
#include <string>

// rules: STN-171
// expect: stone
bool initial() {
  std::smatch hits;
  return hits.ready();
}

// rules: STN-171
// expect: stone: assuming input std::locale
bool failed() {
  const std::string source("red");
  const std::regex key("blue");
  std::smatch hits;
  std::regex_search(source, hits, key);
  return hits.empty();
}

// rules: STN-171
// expect: stone: throws std::regex_error
std::string capture() {
  const std::string source("postcard");
  std::regex key("p(os)tcard");
  std::smatch hits;
  std::regex_match(source, hits, key);
  return hits.str(1);
}

// rules: STN-171
// expect: stone: throws std::regex_error
std::string keep_prefix() {
  const std::string first("xAy");
  const std::string second("B");
  std::regex key("A");
  std::smatch hits;
  std::regex_search(first, hits, key);
  std::smatch saved(hits);
  auto part = saved.prefix();
  std::regex_search(second, hits, key);
  return part.str();
}

// rules: STN-171
// expect: stone: throws std::regex_error
std::string tail_text() {
  const std::string text("abc");
  std::regex key("a");
  std::smatch hits;
  std::regex_search(text, hits, key);
  return hits.suffix().str();
}

// rules: STN-171
// expect: stone: throws std::regex_error
std::string whole() {
  const std::string text("abc");
  std::regex key("b");
  std::smatch hits;
  std::regex_search(text, hits, key);
  return hits[0].str();
}

// rules: STN-171
// expect: not-stone
bool premature() {
  std::smatch hits;
  return hits.empty();
}

// rules: STN-171
// expect: not-stone
std::string lost_source() {
  std::smatch hits;
  std::regex key("k");
  {
    const std::string word("key");
    std::regex_search(word, hits, key);
  }
  return hits.str();
}

// rules: STN-171
// expect: not-stone
std::string invalidated() {
  std::string word("key");
  std::regex key("k");
  std::smatch hits;
  std::regex_search(word, hits, key);
  word.clear();
  return hits.str();
}

// rules: STN-171
// expect: not-stone
auto borrowed() {
  const std::string word("key");
  std::regex key("k");
  std::smatch hits;
  std::regex_search(word, hits, key);
  return hits.prefix();
}

// rules: STN-171
// expect: not-stone
std::smatch escape() {
  const std::string word("key");
  std::regex key("k");
  std::smatch hits;
  std::regex_search(word, hits, key);
  return hits;
}

// rules: STN-171
// expect: not-stone
std::string maybe(bool search) {
  const std::string word("key");
  std::regex key("k");
  std::smatch hits;
  if (search) std::regex_search(word, hits, key);
  return hits.str();
}

// rules: STN-171
// expect: not-stone
std::string stale_reference() {
  const std::string word("key");
  std::regex key("k");
  std::smatch hits;
  std::regex_search(word, hits, key);
  const auto& part = hits.suffix();
  std::regex_match(word, hits, key);
  return part.str();
}

// rules: STN-171
// expect: stone: throws std::regex_error
std::string unmatched() {
  const std::string text("boat");
  std::regex key("jet");
  std::smatch hits;
  std::regex_search(text, hits, key);
  return hits.str();
}

// rules: STN-171
// expect: stone: throws std::regex_error
std::string copy_after_reuse() {
  const std::string first("a");
  const std::string second("ab");
  std::regex key("a");
  std::smatch hits;
  std::regex_search(first, hits, key);
  auto saved = hits;
  std::regex_match(second, hits, key);
  return saved.str();
}

// rules: STN-171
// expect: stone: throws std::regex_error
std::string repeat() {
  const std::string text("skiing");
  std::regex key("ski");
  std::smatch hits;
  std::regex_search(text, hits, key);
  std::regex_match(text, hits, key);
  return hits.str();
}

// rules: STN-171
// expect: not-stone
std::string not_ready_copy() {
  std::smatch hits;
  auto copy = hits;
  return copy.str();
}

// rules: STN-171
// expect: not-stone
std::string previous() {
  const std::string text("west");
  std::regex key("w");
  std::smatch hits;
  std::regex_search(text, hits, key, std::regex_constants::match_prev_avail);
  return hits.str();
}

// rules: STN-171
// expect: not-stone
std::string side_effect(int i) {
  const std::string text("east");
  std::regex key("e");
  std::smatch hits;
  std::regex_search(text, hits, key);
  return hits[++i].str();
}

// rules: STN-171
// expect: not-stone
std::string unknown_pattern() {
  const std::string text("north");
  std::regex key(".*");
  std::smatch hits;
  std::regex_search(text, hits, key);
  return hits.str();
}
