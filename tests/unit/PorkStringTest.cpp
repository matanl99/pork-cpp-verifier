// contracts/pork_string.h mot libstdc++: varje funktion jämförs med
// std::string_view (samma regler som std::string, [string.view.ops]) för alla
// strängar upp till längd 5 över ett alfabet med ett tecken vars höga bit är
// satt (char_traits<char> jämför som unsigned char), alla nålar upp till
// längd 3 och alla positioner till och med size() + 2 och npos.
#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

#include "../../contracts/pork_string.h"

namespace {

std::vector<std::string> allStrings(std::size_t maxLength) {
  const std::string alphabet = {'a', 'b', static_cast<char>(0xE9)};
  std::vector<std::string> out{""};
  for (std::size_t begin = 0; begin < out.size(); ++begin)
    if (out[begin].size() < maxLength)
      for (char c : alphabet) out.push_back(out[begin] + c);
  return out;
}

std::vector<std::size_t> positions(std::size_t n) {
  std::vector<std::size_t> out;
  for (std::size_t p = 0; p <= n + 2; ++p) out.push_back(p);
  out.push_back(std::string_view::npos);
  return out;
}

int sign(int x) { return x < 0 ? -1 : x > 0 ? 1 : 0; }

const std::vector<std::string>& haystacks() {
  static const auto all = allStrings(5);
  return all;
}

const std::vector<std::string>& needles() {
  static const auto all = allStrings(3);
  return all;
}

}  // namespace

TEST(PorkString, NposIsStdNpos) { EXPECT_EQ(PORK_NPOS, std::string_view::npos); }

TEST(PorkString, FindChar) {
  for (const std::string& h : haystacks())
    for (char c : std::string{'a', 'b', static_cast<char>(0xE9), 'z'})
      for (std::size_t p : positions(h.size()))
        ASSERT_EQ(pork_s_find_char(h.data(), h.size(), c, p), std::string_view(h).find(c, p))
            << "'" << h << "'.find('" << c << "', " << p << ")";
}

TEST(PorkString, RfindChar) {
  for (const std::string& h : haystacks())
    for (char c : std::string{'a', 'b', static_cast<char>(0xE9), 'z'})
      for (std::size_t p : positions(h.size()))
        ASSERT_EQ(pork_s_rfind_char(h.data(), h.size(), c, p), std::string_view(h).rfind(c, p))
            << "'" << h << "'.rfind('" << c << "', " << p << ")";
}

TEST(PorkString, Find) {
  for (const std::string& h : haystacks())
    for (const std::string& s : needles())
      for (std::size_t p : positions(h.size()))
        ASSERT_EQ(pork_s_find(h.data(), h.size(), s.data(), s.size(), p), std::string_view(h).find(s, p))
            << "'" << h << "'.find('" << s << "', " << p << ")";
}

TEST(PorkString, Rfind) {
  for (const std::string& h : haystacks())
    for (const std::string& s : needles())
      for (std::size_t p : positions(h.size()))
        ASSERT_EQ(pork_s_rfind(h.data(), h.size(), s.data(), s.size(), p), std::string_view(h).rfind(s, p))
            << "'" << h << "'.rfind('" << s << "', " << p << ")";
}

// find_first_of, find_first_not_of, find_last_of, find_last_not_of,
// every set up to length 3 (the empty set included); a char argument is a
// set of one in the translation, covered by the sets of length 1.
TEST(PorkString, FindOfSets) {
  for (const std::string& h : haystacks())
    for (const std::string& set : needles())
      for (std::size_t p : positions(h.size())) {
        std::string_view v(h);
        ASSERT_EQ(pork_s_find_first_in(h.data(), h.size(), set.data(), set.size(), p, 1), v.find_first_of(set, p))
            << "'" << h << "'.find_first_of('" << set << "', " << p << ")";
        ASSERT_EQ(pork_s_find_first_in(h.data(), h.size(), set.data(), set.size(), p, 0),
                  v.find_first_not_of(set, p))
            << "'" << h << "'.find_first_not_of('" << set << "', " << p << ")";
        ASSERT_EQ(pork_s_find_last_in(h.data(), h.size(), set.data(), set.size(), p, 1), v.find_last_of(set, p))
            << "'" << h << "'.find_last_of('" << set << "', " << p << ")";
        ASSERT_EQ(pork_s_find_last_in(h.data(), h.size(), set.data(), set.size(), p, 0), v.find_last_not_of(set, p))
            << "'" << h << "'.find_last_not_of('" << set << "', " << p << ")";
      }
}

TEST(PorkString, CompareSign) {
  for (const std::string& a : haystacks())
    for (const std::string& b : haystacks())
      ASSERT_EQ(pork_s_compare(a.data(), a.size(), b.data(), b.size()), sign(std::string_view(a).compare(b)))
          << "'" << a << "' vs '" << b << "'";
}

TEST(PorkString, StartsEndsWith) {
  for (const std::string& h : haystacks())
    for (const std::string& s : needles()) {
      ASSERT_EQ(pork_s_starts_with(h.data(), h.size(), s.data(), s.size()) != 0, std::string_view(h).starts_with(s))
          << "'" << h << "'.starts_with('" << s << "')";
      ASSERT_EQ(pork_s_ends_with(h.data(), h.size(), s.data(), s.size()) != 0, std::string_view(h).ends_with(s))
          << "'" << h << "'.ends_with('" << s << "')";
    }
}

// std::string och std::string_view ger samma svar (samma regler i standarden);
// stickprov så att testet inte vilar på det antagandet ensamt.
TEST(PorkString, StringAgreesWithView) {
  for (const std::string& h : haystacks())
    for (const std::string& s : needles())
      for (std::size_t p : positions(h.size())) {
        ASSERT_EQ(h.find(s, p), std::string_view(h).find(s, p));
        ASSERT_EQ(h.rfind(s, p), std::string_view(h).rfind(s, p));
      }
}
