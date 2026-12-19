// STN-238 across translation units: Ledger::audit holds its lock and calls
// Account::balance (account.cpp), the other order of the locks.
// std-trust: builtin
#include "accounts.hpp"

// rules: STN-238
// expect: stone: assuming std::scoped_lock
int Ledger::total() const {
  std::scoped_lock lock(m_);
  return total_;
}

// rules: STN-238
// expect: stone: assuming std::scoped_lock
void Ledger::record(int n) {
  std::scoped_lock lock(m_);
  total_ += n;
}

// rules: STN-238
// expect: not-stone: calls 'Account::balance', which takes the lock of Account, while holding the lock of Ledger
void Ledger::audit(const Account& a) {
  std::scoped_lock lock(m_);
  total_ = a.balance();
}

// One lock after the other: no nesting.
// rules: STN-238
// expect: stone: assuming
void transfer(Account& a, Ledger& l, int n) {
  a.deposit(n);
  l.record(n);
}
