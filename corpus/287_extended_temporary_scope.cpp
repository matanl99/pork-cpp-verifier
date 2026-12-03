// STN-32: en temporär som en referens förlänger livstiden för dör när
// referensen går ur räckvidd; ett lån in i den får inte användas efteråt.
#include <string>
#include <string_view>
#include <vector>

// rules: STN-32
// expect: stone: assuming
std::string make_string() { return "abc"; }

// rules: STN-32, STN-62
// expect: not-stone: loans: 'w' borrows a temporary[*]: 'make_string()', which 's' keeps alive only until it goes out of scope
int after_block() {
  std::string_view w;
  {
    const std::string& s = make_string();
    w = s;
  }
  return static_cast<int>(w.size());
}

// Range-for:s __range förlänger vektorn till slutet av loopen.
// rules: STN-32, STN-62, STN-151
// expect: not-stone: loans: 'w' borrows a temporary[*][*]: 'std::vector<std::string>{make_string()}'
int after_loop() {
  std::string_view w;
  for (const std::string& s : std::vector<std::string>{make_string()}) w = s;
  return static_cast<int>(w.size());
}

// Inom räckvidden lever temporären.
// rules: STN-32, STN-62
// expect: stone: assuming
int inside_block() {
  const std::string& s = make_string();
  const std::string_view w = s;
  return static_cast<int>(w.size());
}

// rules: STN-32, STN-62, STN-151
// expect: stone: assuming
int inside_loop() {
  int n = 0;
  for (const std::string& s : std::vector<std::string>{make_string()}) {
    const std::string_view w = s;
    n += static_cast<int>(w.size());
  }
  return n;
}
