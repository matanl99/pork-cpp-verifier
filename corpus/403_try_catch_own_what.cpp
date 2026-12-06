// STN-175: egna undantagsklasser i källorna. e.what() och undantagsobjektets
// destruktor är dispatch (STN-55): varje override av std::exception::what
// och av destruktorn ska vara Stone. Klasserna står i en egen fil, eftersom
// varje hanterare i en fil med en sådan klass når dem.

// std-trust: builtin

#include <stdexcept>
#include <string>

int parse(const std::string& s);  // ingen definition: betrodd via trust-filen

struct Bad : std::exception {
  const char* p = nullptr;
  // rules: STN-3
  // expect: not-stone: member of non-object type Bad (Bad is polymorphic)
  const char* what() const noexcept override { return p + 1; }
};

// e.what() kan nå Bad::what.
// rules: STN-175
// expect: not-stone: dispatches to non-stone 'Bad::what'
std::string handler_reaches_bad(const std::string& s) {
  try {
    return std::to_string(parse(s));
  } catch (const std::exception& e) {
    return e.what();
  }
}

// En egen destruktor som inte är Stone: varje hanterare når den när
// undantagsobjektet förstörs, också catch (...).
struct Noisy : std::runtime_error {
  using std::runtime_error::runtime_error;
  int* p = nullptr;
  // rules: STN-106
  // expect: not-stone: member of non-object type Noisy
  ~Noisy() override {
    if (p) ++*p;
  }
};

// rules: STN-175
// expect: not-stone: dispatches to non-stone 'Noisy::~Noisy'
int catch_all_noisy(const std::string& s) {
  try {
    return parse(s);
  } catch (...) {
    return -1;
  }
}
