// STN-238 across translation units: Account::settle holds its lock and calls
// Ledger::total (ledger.cpp), which takes the lock of Ledger.
// std-trust: builtin
#include "accounts.hpp"

// rules: STN-238
// expect: stone: assuming std::scoped_lock
int Account::balance() const {
  std::scoped_lock lock(m_);
  return balance_;
}

// rules: STN-238
// expect: stone: assuming std::scoped_lock
void Account::deposit(int n) {
  std::scoped_lock lock(m_);
  balance_ += n;
}

// rules: STN-238
// expect: not-stone: calls 'Ledger::total', which takes the lock of Ledger, while holding the lock of Account
void Account::settle(const Ledger& l) {
  std::scoped_lock lock(m_);
  balance_ = l.total();
}
