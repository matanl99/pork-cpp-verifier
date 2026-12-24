// STN-258: a trusted function says what it touches with PORK_EFFECT; the
// callers are checked against that instead of the worst case, and their
// verdicts say what was declared.

// std-trust: builtin

#include <pork/annotations.hpp>

#include <string>
#include <string_view>

class Channel {
 public:
  PORK_TRUSTED Channel();
  PORK_TRUSTED ~Channel();
  Channel(const Channel&) = delete;
  Channel& operator=(const Channel&) = delete;
  PORK_TRUSTED PORK_EFFECT(self) int send(std::string_view text);
  PORK_TRUSTED PORK_EFFECT(reads) int pending() const;
  PORK_TRUSTED int send_unsaid(std::string_view text);
  // rules: STN-258
  // expect: stone: assuming
  const std::string& name() const { return name_; }

 private:
  PORK_TRUSTED void* handle_ = nullptr;
  std::string name_;
};

struct Session {
  Channel out;
  int sent = 0;
};

// rules: STN-258
// expect: stone: assuming Channel::send (changes only the object, reads its arguments, keeps no loan)
void report(Session& s, std::string_view line) { s.sent += s.out.send(line); }

// rules: STN-258
// expect: stone: assuming Channel::pending (reads its arguments, keeps no loan)
int waiting(const Session& s) { return s.out.pending(); }

// A view into the object survives a call that only reads it.
// rules: STN-258
// expect: stone: assuming Channel::pending
int name_after_reading(Session& s) {
  std::string_view n = s.out.name();
  s.out.pending();
  return static_cast<int>(n.size());
}

// Without the mark, the worst case: the call may write through the view.
// rules: STN-258
// expect: not-stone: loans: operands 'handle_' and 'line[*]' of the call to 'Channel::send_unsaid' may be the same object
void report_unsaid(Session& s, std::string_view line) { s.sent += s.out.send_unsaid(line); }

// self changes the object: a view into it does not survive the call.
// rules: STN-258
// expect: not-stone: loans: changes 's.out' while 'n' borrows
int name_after_sending(Session& s) {
  std::string_view n = s.out.name();
  s.out.send("x");
  return static_cast<int>(n.size());
}

// rules: STN-258
// expect: not-stone: loans: operands 's.out' and 's.out.name_[*]' of the call to 'Channel::send' may be the same object
int send_own_name(Session& s) { return s.out.send(s.out.name()); }
