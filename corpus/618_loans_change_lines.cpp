// STN-62: a change while a variable borrows what it changes names the line
// of the change and the line of the next read of the borrower: after it in
// the source, or earlier in a loop that runs again.
// std-trust: builtin
#include <vector>

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'head' borrows 'v[*]' and is used later (changed at line 12, used at line 14)
int grow_then_read(std::vector<int>& v) {
  const int& head = v[0];
  int pad = 0;
  v.push_back(42);
  pad += 1;
  return head + pad;
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'head' borrows 'v[*]' and is used later (changed at line 24, used at line 23 in the next iteration)
int read_then_grow_in_loop(std::vector<int>& v, int rounds) {
  const int& head = v[0];
  int total = 0;
  for (int k = 0; k < rounds; ++k) {
    total += head;
    v.push_back(k);
  }
  return total;
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'head' borrows 'v[*]' and is used later (changed at line 33, used at line 33)
int grow_with_it(std::vector<int>& v) {
  const int& head = v[0];
  v.push_back(head + 1); return head;
}
