// std-trust: builtin
#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using Buffer = std::array<char, 8>;

class Writer {
  std::span<char> out_;
  int pos_ = 0;

 public:
  // rules: STN-93
  // expect: stone: assuming type std::span
  explicit Writer(std::span<char> out) : out_(out) {}

  // rules: STN-239, STN-77
  // expect: stone: assuming std::array::begin, std::copy_n
  void put(const Buffer& src) { std::copy_n(src.begin(), 4, out_.begin() + pos_); }

  // rules: STN-239, STN-77
  // expect: stone: std::copy
  void text(const std::string& src) { std::copy(src.begin(), src.end(), out_.begin()); }

  // rules: STN-93
  // expect: stone: assuming type std::span
  void reset(std::span<char> out) { out_ = out; }

  // rules: STN-239
  // expect: stone: assuming std::array
  void forward(const Buffer& src) { put(src); }
};

// rules: STN-239
// expect: stone: assuming std::array
void write(Writer& w, const Buffer& src) { w.forward(src); }

// rules: STN-239
// expect: stone: assuming std::array
void separate(Buffer& dst, const Buffer& src) {
  Writer w(dst);
  write(w, src);
}

// rules: STN-239
// expect: not-stone: the span held by the receiver of 'Writer::put' may point into the buffer 'a'
void same(Buffer& a) {
  Writer w(a);
  w.put(a);
}

// rules: STN-239
// expect: not-stone: the span held by argument 1 of 'write' may point into the buffer 'a'
void forwarded(Buffer& a) {
  Writer w(a);
  write(w, a);
}

// rules: STN-239
// expect: not-stone: may point into the buffer 'a'
void string_alias(std::string& a) {
  Writer w(a);
  w.text(a);
}

// rules: STN-239, STN-93
// expect: not-stone: may point into the buffer 'b'
void local_reset(Buffer& a, Buffer& b, bool change) {
  Writer w(a);
  if (change) w.reset(b);
  w.put(b);
}

// rules: STN-239, STN-92
// expect: not-stone: may point into the buffer 'a'
void reset_parameter(Writer& w, Buffer& a) {
  w.reset(a);
  w.put(a);
}

// A back edge can bring a different span into the next iteration.
// rules: STN-239, STN-92
// expect: not-stone: may point into the buffer 'a'
void loop_reset(Writer& w, Buffer& a, int n) {
  for (int i = 0; i < n; ++i) {
    w.put(a);
    w.reset(a);
  }
}

struct TwoSpans {
  std::span<char> out, other;

  // rules: STN-239, STN-77
  // expect: not-stone: 'src[*]' and 'what *this holds
  void put(const Buffer& src) { std::copy_n(src.begin(), 4, out.begin()); }
};

struct Nested {
  Writer w;

  // rules: STN-239
  // expect: not-stone: may point into the buffer 'src'
  void put(const Buffer& src) { w.put(src); }
};

// A writer can also be the argument and the receiver can own the source.
// rules: STN-239
// expect: stone: std::optional
void send_text(const std::optional<std::string>& text, Writer& w) {
  if (text) w.text(*text);
}

struct Owner {
  std::optional<std::string> text;

  // rules: STN-239
  // expect: stone: std::optional
  void send(Writer& w) const { send_text(text, w); }
};

// rules: STN-239
// expect: not-stone: the span held by argument 1 of 'Owner::send' may point into the buffer 'o'
void owner_alias(Owner& o) {
  if (o.text) {
    Writer w(*o.text);
    o.send(w);
  }
}

// rules: STN-239
// expect: stone: std::optional
void owner_separate(const Owner& o, Buffer& a) {
  Writer w(a);
  o.send(w);
}

// A const writer does not impose the writable span condition.
// rules: STN-239
// expect: stone: type std::array
int inspect(const Writer&, const Buffer& src) { return src[0]; }

// rules: STN-239
// expect: stone: type std::array
int read_same(Buffer& a) {
  Writer w(a);
  return inspect(w, a);
}

// A standard stream can be absent from the model's list of operands.
// rules: STN-239
// expect: stone: type std::array
void write_log(std::ostream&, Writer& w, const Buffer& src) { w.put(src); }

// rules: STN-239
// expect: not-stone: cannot identify the span and buffer arguments of 'write_log'
void omitted_stream(Buffer& a) {
  Writer w(a);
  write_log(std::cout, w, a);
}

// Different shared owners can refer to the same array, even through a field.
struct Box {
  std::shared_ptr<Buffer> p;
};

struct Block {
  Buffer data;
};

struct SharedWriter {
  std::span<char> out;

  // rules: STN-239, STN-77
  // expect: stone: std::copy_n
  void put(const Buffer& src) { std::copy_n(src.begin(), 4, out.begin() + 1); }

  // rules: STN-239, STN-236
  // expect: not-stone: may point into the buffer
  void forward(const std::shared_ptr<Buffer>& q) {
    if (q) put(*q);
  }

  // rules: STN-239, STN-236
  // expect: not-stone: may point into the buffer
  void boxed(const Box& b) {
    if (b.p) put(*b.p);
  }

  // rules: STN-239, STN-236
  // expect: not-stone: may point into the buffer
  void copied(const std::shared_ptr<Buffer>& q) {
    auto t = q;
    if (t) put(*t);
  }

  // rules: STN-239, STN-236
  // expect: not-stone: may point into the buffer
  void locked(const std::weak_ptr<Buffer>& q) {
    if (auto t = q.lock()) put(*t);
  }

  // rules: STN-239, STN-236
  // expect: not-stone: may point into the buffer
  void part(const std::shared_ptr<Block>& q) {
    auto t = q;
    if (t) put(t->data);
  }
};

// rules: STN-239, STN-236
// expect: not-stone: calls non-stone 'SharedWriter::forward'
void shared_alias() {
  auto p = std::make_shared<Buffer>();
  auto q = p;
  SharedWriter w{*p};
  w.forward(q);
}

// rules: STN-239, STN-236
// expect: not-stone: calls non-stone 'SharedWriter::boxed'
void boxed_alias() {
  auto p = std::make_shared<Buffer>();
  auto q = p;
  SharedWriter w{*p};
  Box b{q};
  w.boxed(b);
}

// rules: STN-239, STN-236
// expect: not-stone: calls non-stone 'SharedWriter::copied'
void copied_alias() {
  auto p = std::make_shared<Buffer>();
  auto q = p;
  SharedWriter w{*p};
  w.copied(q);
}

// rules: STN-239, STN-236
// expect: not-stone: the span held by the receiver of 'SharedWriter::locked'
void locked_alias() {
  auto p = std::make_shared<Buffer>();
  std::weak_ptr<Buffer> q = p;
  SharedWriter w{*p};
  w.locked(q);
}

// rules: STN-239, STN-236
// expect: not-stone: calls non-stone 'SharedWriter::part'
void part_alias() {
  auto p = std::make_shared<Block>();
  auto q = p;
  SharedWriter w{p->data};
  w.part(q);
}

// Moving an owner into a call does not move its elements away from a span.
struct MoveWriter {
  std::span<char> out;

  // rules: STN-239, STN-77
  // expect: stone: std::copy_n
  void put(const Buffer& src) { std::copy_n(src.begin(), 4, out.begin() + 1); }

  // rules: STN-239, STN-77
  // expect: stone: std::copy_n
  void put_vector(const std::vector<char>& src) { std::copy_n(src.begin(), 4, out.begin() + 1); }
};

// rules: STN-239
// expect: not-stone: may point into the buffer
void take_owner(MoveWriter& w, std::unique_ptr<Buffer> p) {
  if (p) w.put(*p);
}

// rules: STN-239
// expect: not-stone: may point into the buffer
void move_again(MoveWriter& w, std::unique_ptr<Buffer> p) {
  auto t = std::move(p);
  if (t) w.put(*t);
}

// rules: STN-239
// expect: not-stone: may point into the buffer
void take_vector(MoveWriter& w, std::vector<char> v) {
  w.put_vector(v);
}

// rules: STN-239
// expect: not-stone: may point into the buffer
void move_vector_again(MoveWriter& w, std::vector<char> v) {
  auto t = std::move(v);
  w.put_vector(t);
}

// rules: STN-239
// expect: not-stone: which may be empty, to 'take_owner'
void moved_owner_alias() {
  auto p = std::make_unique<Buffer>();
  MoveWriter w{*p};
  take_owner(w, std::move(p));
}

// rules: STN-239
// expect: not-stone: calls non-stone 'take_vector'
void moved_vector_alias() {
  std::vector<char> v(8);
  MoveWriter w{v};
  take_vector(w, std::move(v));
}

// rules: STN-239
// expect: stone: std::copy_n
void inline_storage(MoveWriter& w, Buffer a) { w.put(a); }

// A move into an output reference can change which allocation it owns.
// rules: STN-239
// expect: not-stone: may point into the buffer
void transfer_to_reference(MoveWriter& w, std::vector<char> v, std::vector<char>& out) {
  out = std::move(v);
  w.put_vector(out);
}
