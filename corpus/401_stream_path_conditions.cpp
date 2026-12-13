// STN-170 och STN-171 (tillägg): en fil-ström öppnas också med en
// std::filesystem::path (STN-174), och en inläsning får stå som operand till
// &&, || och ! i villkoret i if, while och for. Övriga operander är utan
// sidoeffekter; ett mål läses i en senare operand efter inläsningen.

// std-trust: builtin

#include <filesystem>
#include <fstream>
#include <istream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// ---- path som filnamn

// rules: STN-170, STN-171, STN-174
// expect: stone: assuming input std::ifstream, type std::filesystem::path
int open_path(const std::filesystem::path& p) {
  std::ifstream in(p);
  int n = 0;
  in >> n;
  return n;
}

// En temporär path: konstruktorn läser namnet och sparar det inte.
// rules: STN-171, STN-174
// expect: stone: assuming input std::ifstream, std::filesystem::operator/, std::filesystem::path::path, std::operator+, std::to_string, type std::allocator, type std::basic_string, type std::char_traits, type std::filesystem::path
int open_joined(const std::filesystem::path& dir, int year) {
  std::ifstream in(dir / (std::to_string(year) + ".txt"));
  int n = 0;
  in >> n;
  return n;
}

// rules: STN-170, STN-174
// expect: stone: assuming output std::ofstream, type std::filesystem::path
void write_path(const std::filesystem::path& p, int n) {
  std::ofstream out(p, std::ios::app);
  out << n;
}

// rules: STN-170, STN-174
// expect: stone: assuming input std::fstream, output std::fstream, type std::filesystem::path
void write_fstream(const std::filesystem::path& p, int n) {
  std::fstream f(p, std::ios::in | std::ios::out);
  f << n;
}

// Strömmen lånar inte path: en ändring efter öppningen är tillåten.
// rules: STN-171, STN-174
// expect: stone: assuming input std::ifstream, std::basic_string::size, std::filesystem::path::native, std::filesystem::path::operator/=, type std::allocator, type std::basic_string, type std::char_traits, type std::filesystem::path
int change_after_open(std::filesystem::path p) {
  std::ifstream in(p);
  p /= "other";
  int n = 0;
  in >> n;
  return n + static_cast<int>(p.native().size());
}

// rules: STN-171
// expect: not-stone: local variable 'in' of type std::ifstream is opened with a path of type const value_type * (STN-171: a std::string, a std::filesystem::path or a literal)
int open_c_str(const std::filesystem::path& p) {
  std::ifstream in(p.c_str());
  int n = 0;
  in >> n;
  return n;
}

// rules: STN-171
// expect: not-stone: local variable 'in' of type std::ifstream is opened with a mode that is not a constant (STN-171)
int open_runtime_mode(const std::filesystem::path& p, std::ios::openmode m) {
  std::ifstream in(p, m);
  int n = 0;
  in >> n;
  return n;
}

// En std::istringstream öppnar ingen fil: en path är fortfarande inte dess text.
// rules: STN-171
// expect: not-stone
int istringstream_from_path(const std::filesystem::path& p) {
  std::istringstream in(p);
  int n = 0;
  in >> n;
  return n;
}

// ---- inläsning i ett sammansatt villkor

// rules: STN-171
// expect: stone: assuming input std::istream&, std::basic_string::basic_string, type std::allocator, type std::basic_string, type std::char_traits
int read_exact(std::istream& in) {
  int a = 0;
  std::string extra;
  if (!(in >> a) || (in >> extra)) return -1;
  return a;
}

// rules: STN-171
// expect: stone: assuming input std::istream&
int read_checked(std::istream& in) {
  int n = 0;
  if (!(in >> n) || n < 0) return -1;
  return n;
}

// rules: STN-171
// expect: stone: assuming input std::istream&
int two_streams(std::istream& a, std::istream& b) {
  int x = 0;
  int y = 0;
  int s = 0;
  while ((a >> x) && (b >> y)) s += x - y;
  return s;
}

// rules: STN-171
// expect: stone: assuming input std::istream&
int not_not(std::istream& in) {
  int n = 0;
  if (!(!(in >> n) || n < 0)) return n;
  return -1;
}

// rules: STN-171
// expect: stone: assuming input std::istream&
int for_condition(std::istream& in) {
  int n = 0;
  int s = 0;
  for (int i = 0; i < 10 && (in >> n); ++i) s += n;
  return s;
}

// En tabellrad som läses och prövas i ett villkor, förenklad.
struct Row {
  int column;
  long first;
  long last;
  long tax;
};

// rules: STN-171, STN-174
// expect: stone: assuming input std::ifstream, std::basic_string::basic_string, std::filesystem::operator/, std::filesystem::path::path, std::vector::push_back, std::vector::vector, type std::allocator, type std::basic_istringstream, type std::basic_string, type std::char_traits, type std::filesystem::path, type std::vector
std::vector<Row> read_table(const std::filesystem::path& dir) {
  std::ifstream file(dir / "table.txt");
  std::vector<Row> table;
  std::string line;
  while (std::getline(file, line)) {
    std::istringstream fields(line);
    Row row{};
    std::string extra;
    if (!(fields >> row.column >> row.first >> row.last >> row.tax) || (fields >> extra) || row.column <= 0)
      return {};
    table.push_back(row);
  }
  return table;
}

// Målet läses före kedjan: n kan vara otilldelad.
// rules: STN-17, STN-171
// expect: not-stone: local variable 'n' may be read before it is assigned
int read_before(std::istream& in) {
  int n;
  if (n < 0 || !(in >> n)) return -1;
  return n;
}

// Ett mål utan värde, också i en senare operand (STN-171: en misslyckad
// läsning lämnar det som det var).
// rules: STN-171
// expect: not-stone: local variable 'b' is read into before it is assigned (STN-171: a failed read leaves it as it was)
int target_without_value(std::istream& in) {
  int a = 0;
  int b;
  if ((in >> a) && (in >> b)) return b;
  return a;
}

// rules: STN-171
// expect: not-stone: reads from std::istream& inside an expression (STN-171: only as a statement or the whole condition)
int read_ternary(std::istream& in) {
  int n = 0;
  return (in >> n) ? n : -1;
}

// rules: STN-171
// expect: not-stone: reads from std::istream& inside an expression (STN-171: only as a statement or the whole condition)
int read_comma(std::istream& in) {
  int n = 0;
  if (((in >> n), n > 0)) return n;
  return -1;
}

// En annan operand med sidoeffekt.
// rules: STN-21, STN-171
// expect: not-stone: side effect inside expression: call to 'std::vector<int>::push_back' modifies its arguments
int effect_operand(std::istream& in, std::vector<int>& v) {
  int n = 0;
  if ((in >> n) && (v.push_back(n), true)) return n;
  return -1;
}

// En vy av målet används efter inläsningen.
// rules: STN-171
// expect: not-stone: loans: changes 's' while 'w' borrows 's[*]' and is used later (changed at line 211, used at line 211)
std::size_t view_after_read(std::istream& in) {
  std::string s = "abc";
  std::string_view w = s;
  if ((in >> s) && !w.empty()) return w.size();
  return 0;
}
