// STN-251: an ignored attribute on a local declaration of a function in
// another unit rejects that function too.

// rules: STN-251
// expect: not-stone: a declaration at
int marked(int x) { return x + 1; }
// rules: STN-251
// expect: not-stone: calls non-stone 'marked'
int use_marked(int x) { return marked(x); }
// rules: STN-251
// expect: stone
int unmarked(int x) { return x + 2; }
