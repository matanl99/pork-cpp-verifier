// STN-170: insättningskedjor till std::cout, std::cerr och std::clog som hel
// sats. Strömmen är ingen plats i programmets data; de insatta värdena läses.

#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

struct Person {
  std::string name;
  int age;
};

// rules: STN-170
// expect: stone: assuming output std::cout
void print_person(const Person& p) { std::cout << p.name << " " << p.age << std::endl; }

// rules: STN-170
// expect: stone: assuming output std::clog
int area_logged(int w, int h) {
  std::clog << "area " << w << 'x' << h << '\n';
  return w * h;
}

// rules: STN-170
// expect: stone: assuming output std::cerr
void warn(std::string_view what) { std::cerr << "warning: " << what << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void print_hex(unsigned v) { std::cout << std::hex << std::setw(8) << std::setfill('0') << v << std::dec << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void loop_log(const std::vector<int>& v) {
  for (const int x : v) std::cout << x << ' ';
  std::cout << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::clog
int caller(int w, int h) { return area_logged(w, h); }

// --- underkänns ---

// a parameter: every caller must give a C string (474).
// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 's'
void c_string(const char* s) { std::cout << s << '\n'; }

// x is a value parameter that nothing borrows: the call cannot see it (STN-20).
// rules: STN-170, STN-20
// expect: stone: assuming output std::cout
void effect(int x) { std::cout << ++x << '\n'; }

// rules: STN-170
// expect: not-stone: expression of type
bool in_expression(int x) { return (std::cout << x).good(); }

// En std::ostream&-parameter (358); std::cout som argument (korpus 465).
// rules: STN-170
// expect: stone: assuming output std::ostream&
void sink(std::ostream& o) { o << 0; }
// rules: STN-170
// expect: stone: assuming output std::cout, output std::ostream&
void pass_stream() { sink(std::cout); }

// Inläsning (STN-171, korpus 391).
// rules: STN-171
// expect: stone: assuming input std::cin
void read_in(int& x) { std::cin >> x; }

// rules: STN-170
// expect: not-stone: loans: changes 'v' while 'r' borrows
void dangling(std::vector<std::string>& v) {
  const std::string& r = v[0];
  v.push_back("x");
  std::cout << r.size() << '\n';  // size(): läsningen syns för ASan
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"print_person", [] { print_person(Person{"Ada", 36}); return 0; }},
    {"area_logged", [] { return area_logged(2, 3) == 6 ? 0 : 1; }},
    {"warn", [] { warn("w"); return 0; }},
    {"print_hex", [] { print_hex(255u); return 0; }},
    {"loop_log", [] { loop_log({1, 2, 3}); return 0; }},
    {"caller", [] { return caller(2, 3) == 6 ? 0 : 1; }},
    {"dangling", [] { std::vector<std::string> v{"a string that is long enough to live on the heap"}; dangling(v); return 0; }})
#endif
