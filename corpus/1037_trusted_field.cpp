// STN-257: a field marked PORK_TRUSTED holds a C library's handle; the
// class keeps it to itself, so the class is a type for its users. Every
// way of not keeping it to itself is rejected with the reason.
#include <pork/annotations.hpp>

#include <optional>
#include <string_view>
#include <utility>

extern "C" {
struct lib_conn;
}

class Channel {
 public:
  PORK_TRUSTED static std::optional<Channel> open(std::string_view endpoint);
  PORK_TRUSTED Channel(Channel&&) noexcept;
  PORK_TRUSTED ~Channel();
  Channel(const Channel&) = delete;
  Channel& operator=(const Channel&) = delete;
  PORK_TRUSTED int send(int value);

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};

// rules: STN-257
// expect: stone: assuming Channel::send, trusted field Channel::handle_
int greet(Channel& ch) { return ch.send(1); }

// A moved-from object is used after std::move.
// rules: STN-257, STN-57
// expect: not-stone: 'a' is used after std::move(a)
int after_move(Channel a) {
  Channel b(std::move(a));
  return a.send(1) + b.send(2);
}

// An opaque struct, a file descriptor, two marked fields.
class Conn {
 public:
  PORK_TRUSTED Conn();
  PORK_TRUSTED ~Conn();
  Conn(const Conn&) = delete;
  Conn& operator=(const Conn&) = delete;
  PORK_TRUSTED int send(int value);

 private:
  PORK_TRUSTED lib_conn* c_ = nullptr;
  PORK_TRUSTED int fd_ = -1;
};

// rules: STN-257
// expect: stone: assuming Conn::send, trusted field Conn::c_, trusted field Conn::fd_
int use_conn(Conn& c) { return c.send(7); }

class Peek {
 public:
  PORK_TRUSTED Peek();
  PORK_TRUSTED ~Peek();
  Peek(const Peek&) = delete;
  Peek& operator=(const Peek&) = delete;
  // rules: STN-257
  // expect: not-stone: member of non-object type Peek (field 'handle_' of Peek is marked PORK_TRUSTED, but 'Peek::open' names it and is not PORK_TRUSTED (STN-257))
  bool open() const { return handle_ != nullptr; }

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};

// A pointer to the member names the field as well.
class Pointed {
 public:
  PORK_TRUSTED Pointed();
  PORK_TRUSTED ~Pointed();
  Pointed(const Pointed&) = delete;
  Pointed& operator=(const Pointed&) = delete;
  PORK_TRUSTED int send(int v);
  // rules: STN-257
  // expect: not-stone: member of non-object type Pointed (field 'handle_' of Pointed is marked PORK_TRUSTED, but 'Pointed::reset' names it and is not PORK_TRUSTED (STN-257))
  void reset() { this->*(&Pointed::handle_) = nullptr; }

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};

// rules: STN-257
// expect: not-stone: parameter 'p' has type Pointed & (field 'handle_' of Pointed is marked PORK_TRUSTED, but 'Pointed::reset' names it and is not PORK_TRUSTED (STN-257))
int use_pointed(Pointed& p) { return p.send(1); }

// Outside a body: a static member's initializer and a default argument
// (evaluated by the caller, also for a trusted function).
class Published {
  PORK_TRUSTED void* handle_ = nullptr;

 public:
  PORK_TRUSTED Published();
  PORK_TRUSTED ~Published();
  Published(const Published&) = delete;
  Published& operator=(const Published&) = delete;
  PORK_TRUSTED int send(int v);
  static constexpr auto member = &Published::handle_;
};

// rules: STN-257
// expect: not-stone: parameter 'p' has type Published & (field 'handle_' of Published is marked PORK_TRUSTED, but 'Published::member' names it outside a PORK_TRUSTED member function (STN-257))
int use_published(Published& p) { return p.send(1); }

class Defaulted {
 public:
  PORK_TRUSTED Defaulted();
  PORK_TRUSTED ~Defaulted();
  Defaulted(const Defaulted&) = delete;
  Defaulted& operator=(const Defaulted&) = delete;
  PORK_TRUSTED int send(int v);
  PORK_TRUSTED static void visit(void* Defaulted::* p = &Defaulted::handle_);

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};

// rules: STN-257
// expect: not-stone: parameter 'd' has type Defaulted & (field 'handle_' of Defaulted is marked PORK_TRUSTED, but a default argument of 'Defaulted::visit' names it (STN-257))
int use_defaulted(Defaulted& d) { return d.send(1); }

// Outside the body of a function: a template argument's default and a
// type, also for a trusted function.
class Templated {
  PORK_TRUSTED void* handle_ = nullptr;

 public:
  PORK_TRUSTED Templated();
  PORK_TRUSTED ~Templated();
  Templated(const Templated&) = delete;
  Templated& operator=(const Templated&) = delete;
  PORK_TRUSTED int send(int v);
  template <auto P = &Templated::handle_>
  PORK_TRUSTED static constexpr auto get() {
    return P;
  }
};

// rules: STN-257
// expect: not-stone: parameter 't' has type Templated & (field 'handle_' of Templated is marked PORK_TRUSTED, but the declaration of 'Templated::get' names it outside its body (STN-257))
int use_templated(Templated& t) { return t.send(1); }

class Typed {
  PORK_TRUSTED void* handle_ = nullptr;

 public:
  PORK_TRUSTED Typed();
  PORK_TRUSTED ~Typed();
  Typed(const Typed&) = delete;
  Typed& operator=(const Typed&) = delete;
  PORK_TRUSTED int send(int v);
  PORK_TRUSTED static decltype(&Typed::handle_) get();
};

// rules: STN-257
// expect: not-stone: parameter 't' has type Typed & (field 'handle_' of Typed is marked PORK_TRUSTED, but the declaration of 'Typed::get' names it outside its body (STN-257))
int use_typed(Typed& t) { return t.send(1); }

class Lambda {
 public:
  PORK_TRUSTED Lambda();
  PORK_TRUSTED ~Lambda();
  Lambda(const Lambda&) = delete;
  Lambda& operator=(const Lambda&) = delete;
  // rules: STN-257
  // expect: trusted
  PORK_TRUSTED int send(int v) {
    auto f = [this] { return handle_ != nullptr; };
    return f() ? v : 0;
  }

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};

// rules: STN-257
// expect: not-stone: parameter 'l' has type Lambda & (field 'handle_' of Lambda is marked PORK_TRUSTED, but a lambda or local class in 'Lambda::send' names it (STN-257))
int use_lambda(Lambda& l) { return l.send(1); }

class Copied {
 public:
  PORK_TRUSTED Copied();
  PORK_TRUSTED int send(int v);

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};

// rules: STN-257
// expect: not-stone: parameter 'c' has type Copied & (field 'handle_' of Copied is marked PORK_TRUSTED, but the implicit copy constructor copies it (STN-257))
int use_copied(Copied& c) { return c.send(1); }

class Unset {
 public:
  // rules: STN-257
  // expect: not-stone: member of non-object type Unset (field 'handle_' of Unset is marked PORK_TRUSTED, but 'Unset::Unset' is not PORK_TRUSTED and it has no initializer (STN-257))
  explicit Unset(int) {}
  PORK_TRUSTED ~Unset();
  Unset(const Unset&) = delete;
  Unset& operator=(const Unset&) = delete;

 private:
  PORK_TRUSTED void* handle_;
};

class Friendly {
  friend int poke(Friendly&);

 public:
  PORK_TRUSTED Friendly();
  PORK_TRUSTED ~Friendly();
  Friendly(const Friendly&) = delete;
  Friendly& operator=(const Friendly&) = delete;
  PORK_TRUSTED int send(int v);

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};

// rules: STN-257
// expect: not-stone: parameter 'f' has type Friendly & (field 'handle_' of Friendly is marked PORK_TRUSTED, but the class has friends (STN-257))
int use_friendly(Friendly& f) { return f.send(1); }

// A mark on a public field is no longer without effect.
struct Bare {
  PORK_TRUSTED int fd = -1;
};

// rules: STN-257
// expect: not-stone: parameter 'b' has type Bare & (field 'fd' of Bare is marked PORK_TRUSTED, but it is not private (STN-257))
int use_bare(Bare& b) { return b.fd; }
