#include <array>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

// Två specialiseringar av std::basic_string i samma funktion: båda skrivs.
std::size_t both(const std::string& a, const std::wstring& b) { return a.size() + b.size(); }

// Flera metoder i samma klass blir en post.
int last(const std::vector<int>& v) { return v.empty() ? 0 : v.back(); }

// En vy: std::char_traits följer med std::string_view.
std::size_t view_size(std::string_view s) { return s.size(); }

// Fri funktion och utskrift.
void greet(const std::string& name) { std::cout << name + "!" << '\n'; }

// Utan alias: std::array.
int first(const std::array<int, 3>& a) { return a[0]; }
