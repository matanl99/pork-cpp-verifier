// STN-215: std::source_location is a value type that borrows nothing: one
// pointer to a constant record with static storage.
// std-trust: builtin

#include <source_location>

// rules: STN-215
// expect: stone: assuming std::source_location
unsigned this_line() { return std::source_location::current().line(); }

// rules: STN-215
// expect: stone: assuming std::source_location
unsigned caller_line(std::source_location at = std::source_location::current()) { return at.line(); }

// rules: STN-215
// expect: stone: assuming std::source_location
unsigned from_caller() { return caller_line(); }

struct Event {
  int code;
  std::source_location at;
};

// rules: STN-215
// expect: stone: assuming std::source_location
Event raise(int code) { return {code, std::source_location::current()}; }

// rules: STN-215
// expect: stone: assuming std::source_location
unsigned event_column(const Event& e) { return e.at.column() + e.at.line(); }

// The text is followed as a loan of the object.
// rules: STN-215
// expect: not-stone: returns a loan of
const char* file_here() { return std::source_location::current().file_name(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"this_line", [] { return this_line() > 0 ? 0 : 1; }},
               {"from_caller", [] { return from_caller() > 0 ? 0 : 1; }},
               {"event_column", [] { Event e = raise(3); return e.code == 3 && event_column(e) > 0 ? 0 : 1; }})
#endif
