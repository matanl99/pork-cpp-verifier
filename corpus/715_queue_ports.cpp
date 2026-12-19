// STN-207: a queue port is an interface marked PORK_QUEUE (or named by a
// trust file's `queue C` line, corpus 715's .trust) whose implementation
// passes the messages on to another thread or process. What goes through it
// is a value, a view the implementation copies before it returns, a
// std::unique_ptr moved in or a std::shared_ptr<const T>; what comes back is
// a new value. A call is the assumption `queue C`; an implementation in the
// analysed sources keeps no loan of a message after the call.
// std-trust: builtin
#include <any>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pork/annotations.hpp>

struct Reading {
  int sensor;
  long value;
};
struct Batch {
  std::vector<Reading> items;
};
struct Reply {
  std::string response;
  bool shutdown = false;
};

class PORK_QUEUE IDataOut {
 public:
  virtual ~IDataOut() = default;
  virtual void publish(std::string_view data) = 0;
  virtual void send(const Reading& r) = 0;
  virtual void send_all(std::span<const Reading> rs) = 0;
  virtual void send_owned(std::unique_ptr<Batch> b) = 0;
  virtual void send_frozen(std::shared_ptr<const Batch> b) = 0;
  virtual std::optional<Reading> try_receive() = 0;
};

class PORK_QUEUE ICommands {
 public:
  virtual ~ICommands() = default;
  virtual Reply on_command(std::string_view command) = 0;
};

// Named in the trust file instead of marked.
class IAudit {
 public:
  virtual ~IAudit() = default;
  virtual void record(std::string_view line) = 0;
};

// rules: STN-207
// expect: stone: assuming queue IDataOut
void publish_name(IDataOut& out, const std::string& name) {
  out.publish(name);
}

// The sender changes its copy after the call.
// rules: STN-207
// expect: stone: assuming queue IDataOut
void send_reading(IDataOut& out, int sensor) {
  Reading r{sensor, 3};
  out.send(r);
  r.value = 4;
  out.send(r);
}

// rules: STN-207
// expect: stone: assuming queue IDataOut
void send_some(IDataOut& out, const std::vector<Reading>& rs) {
  out.send_all(rs);
}

// rules: STN-207
// expect: stone: assuming queue IDataOut
void send_batch(IDataOut& out) {
  auto b = std::make_unique<Batch>();
  b->items.push_back({1, 2});
  out.send_owned(std::move(b));
}

// rules: STN-207
// expect: stone: assuming queue IDataOut
void send_frozen(IDataOut& out) {
  auto b = std::make_shared<const Batch>();
  out.send_frozen(b);
}

// rules: STN-207
// expect: stone: assuming queue IDataOut
long next_value(IDataOut& out) {
  std::optional<Reading> r = out.try_receive();
  return r ? r->value % 1000 : 0;
}

// rules: STN-207
// expect: stone: assuming queue ICommands
bool stops(ICommands& c) {
  return c.on_command("stop").shutdown;
}

// rules: STN-207
// expect: stone: assuming queue IAudit
void audit(IAudit& a) {
  a.record("started");
}

// A reference into what was moved into the queue: the other side owns it.
// rules: STN-207
// expect: not-stone: changes 'b' while 'keep' borrows 'b[*]' and is used later
void keeps_into_sent(IDataOut& out) {
  auto b = std::make_unique<Batch>();
  Batch& keep = *b;
  out.send_owned(std::move(b));
  keep.items.push_back({3, 4});
}

// The receiving side, in the analysed sources: a message is valid only
// during the call.
class Core final : public ICommands {
 public:
  // rules: STN-207
  // expect: stone: assuming
  Reply on_command(std::string_view command) override {
    last_ = std::string(command);
    return Reply{last_, command == "stop"};
  }

 private:
  std::string last_;
};

class PORK_QUEUE IRequests {
 public:
  // rules: STN-207
  // expect: stone
  virtual ~IRequests() = default;
  virtual Reply on_request(std::string_view request) = 0;
};

class Keeper final : public IRequests {
 public:
  // rules: STN-207
  // expect: not-stone: keeps a loan of 'request' after the call: a message of the queue port 'IRequests' is valid only during the call (STN-207)
  Reply on_request(std::string_view request) override {
    kept_ = request;
    return Reply{};
  }

 private:
  std::string_view kept_;
};

// One bad message makes every call of the port fail.
struct Tagged {
  std::string_view tag;
  int v;
};
class PORK_QUEUE IByPointer {
 public:
  virtual ~IByPointer() = default;
  virtual void send(const Reading* r) = 0;
};
class PORK_QUEUE IByReference {
 public:
  virtual ~IByReference() = default;
  virtual void fill(Reading& r) = 0;
};
class PORK_QUEUE IBorrowing {
 public:
  virtual ~IBorrowing() = default;
  virtual void send(Tagged t) = 0;
};
class PORK_QUEUE IShared {
 public:
  virtual ~IShared() = default;
  virtual void send(std::shared_ptr<Batch> b) = 0;
};
class PORK_QUEUE IReplyTo {
 public:
  virtual ~IReplyTo() = default;
  virtual void subscribe(ICommands& back) = 0;
};
class PORK_QUEUE IGivesView {
 public:
  virtual ~IGivesView() = default;
  virtual std::string_view peek() = 0;
};
class PORK_QUEUE INotInterface {
 public:
  virtual ~INotInterface() = default;
  // rules: STN-207
  // expect: stone
  virtual void send(int k) { (void)k; }
};

// rules: STN-207
// expect: not-stone: whose message 'send' takes 'r' as a pointer the port may keep: the other side may share it with the caller (STN-207)
void by_pointer(IByPointer& p) {
  Reading r{1, 2};
  p.send(&r);
}

// rules: STN-207
// expect: not-stone: whose message 'fill' takes 'r' as a reference the port may write or keep
void by_reference(IByReference& p) {
  Reading r{1, 2};
  p.fill(r);
}

// rules: STN-207
// expect: not-stone: whose message 'send' takes 't' as Tagged, which borrows
void borrowing(IBorrowing& p, std::string_view s) {
  p.send(Tagged{s, 1});
}

// rules: STN-207
// expect: not-stone: takes 'b' as a std::shared_ptr of Batch that both sides may write
void shared(IShared& p) {
  p.send(std::make_shared<Batch>());
}

// A std::shared_ptr of a mutable object anywhere in a message: in a field,
// in a std template's element, or behind a std::shared_ptr<const T>.
struct Holder {
  std::shared_ptr<int> p;
};
class PORK_QUEUE ISharedField {
 public:
  virtual ~ISharedField() = default;
  virtual void send(const Holder& h) = 0;
};
class PORK_QUEUE ISharedElement {
 public:
  virtual ~ISharedElement() = default;
  virtual void send(std::optional<std::shared_ptr<int>> p) = 0;
};
class PORK_QUEUE ISharedBehindConst {
 public:
  virtual ~ISharedBehindConst() = default;
  virtual void send(std::shared_ptr<const Holder> h) = 0;
};

// rules: STN-207
// expect: not-stone: whose message 'send' takes 'h' as Holder, which holds a std::shared_ptr of int that both sides may write in the field 'p' of Holder
int shared_field(ISharedField& q) {
  Holder h{std::make_shared<int>(1)};
  q.send(h);
  return *h.p;
}

// rules: STN-207
// expect: not-stone: whose message 'send' takes 'p' as std::optional<std::shared_ptr<int>>, which holds a std::shared_ptr of int that both sides may write
void shared_element(ISharedElement& q) {
  q.send(std::make_shared<int>(1));
}

// rules: STN-207
// expect: not-stone: whose message 'send' takes 'h' as a std::shared_ptr of const Holder, which holds a std::shared_ptr of int that both sides may write
void shared_behind_const(ISharedBehindConst& q) {
  q.send(std::make_shared<const Holder>(Holder{std::make_shared<int>(1)}));
}

// A type that hides what it holds may hold a std::shared_ptr of anything.
struct Callback {
  std::function<int()> f;
};
class PORK_QUEUE IAny {
 public:
  virtual ~IAny() = default;
  virtual void send(std::any m) = 0;
};
class PORK_QUEUE ICallback {
 public:
  virtual ~ICallback() = default;
  virtual void send(const Callback& c) = 0;
};

// rules: STN-207
// expect: not-stone: whose message 'send' takes 'm' as std::any, which may hold a std::shared_ptr that both sides may write
int sends_any(IAny& q) {
  auto p = std::make_shared<int>(1);
  std::any m = p;
  q.send(m);
  return *p;
}

// rules: STN-207
// expect: not-stone: takes 'c' as Callback, which holds a std::function, whose target may hold a std::shared_ptr that both sides may write in the field 'f' of Callback
void sends_callback(ICallback& q) {
  q.send(Callback{[] { return 1; }});
}

// rules: STN-207
// expect: not-stone: whose message 'subscribe' takes 'back' as a reference the port may write or keep
void reply_to(IReplyTo& p, ICommands& me) {
  p.subscribe(me);
}

// rules: STN-207
// expect: not-stone: whose message 'peek' gives std::basic_string_view<char>, which borrows: what is received shall be a new value (STN-207)
long peeks(IGivesView& p) {
  return static_cast<long>(p.peek().size());
}

// rules: STN-207
// expect: not-stone: whose member 'send' is not pure virtual: a queue port is an interface (STN-207)
void not_interface(INotInterface& p) {
  p.send(3);
}
