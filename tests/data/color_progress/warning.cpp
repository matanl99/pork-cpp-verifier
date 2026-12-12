// A unit with a clang warning (an unused static function), for the
// progress line test in check_color.py.
static int unused_helper(int x) { return x + 1; }
int used(int x) { return x; }
