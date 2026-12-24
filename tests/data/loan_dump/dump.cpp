// --dump-loan-summary: the final loan summary of a function and of the
// lambdas in it (tests/check_loan_dump.py).
#include <memory>
#include <set>
#include <string_view>
#include <vector>

void add(std::set<int>& v) { v.insert(1); }

int with_lambda(std::set<int>& v) {
  if (v.empty()) return 0;
  const int& r = *v.begin();
  auto f = [&v] { v.insert(1); };
  f();
  return r;
}

struct View {
  std::string_view s;
};
void keep(View& out, std::string_view t) { out.s = t; }

void drop(std::unique_ptr<int>& p) { p.reset(); }

int pure(int a) { return a + 1; }

int bad(std::vector<int>& v) {
  if (v.empty()) return 0;
  int& r = v[0];
  v.push_back(1);
  return r;
}
