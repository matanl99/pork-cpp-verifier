// STN-186, STN-88: a std::shared_ptr<T> that a Stone function receives may
// be the last owner, and then destroys the object there. Where the program
// fills a std::shared_ptr<T> outside the owner model (a raw pointer to an
// object it does not own), the Stone functions that can receive one are
// rejected, as for std::unique_ptr<T>.
// std-trust: builtin
#include <memory>

struct Reading {
  int level = 0;
};

struct Sample {
  int value = 0;
};

// rules: STN-186
// expect: not-stone: which takes ownership of a raw pointer (STN-186)
int last_level(std::shared_ptr<Reading> p) {
  return p ? p->level : 0;
}

// Not Stone (takes the address of a local): the origin outside the model.
// rules: STN-186
// expect: not-stone
int wrap_local() {
  Reading local{3};
  std::shared_ptr<Reading> p(&local);
  return last_level(std::move(p));
}

// The same form with make_shared: no raw origin for Sample.
// rules: STN-88
// expect: stone: assuming
int last_value(std::shared_ptr<Sample> p) {
  return p ? p->value : 0;
}

// rules: STN-88
// expect: stone: assuming
int made_value() {
  return last_value(std::make_shared<Sample>(Sample{4}));
}
