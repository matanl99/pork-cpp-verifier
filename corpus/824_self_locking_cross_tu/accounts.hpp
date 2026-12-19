#pragma once
#include <mutex>

// Two self-locking classes (STN-238) whose member functions are defined in
// two units; each may call the other while holding its own lock.
class Ledger;

class Account {
 public:
  int balance() const;
  void deposit(int n);
  void settle(const Ledger& l);

 private:
  mutable std::mutex m_;
  int balance_ = 0;
};

class Ledger {
 public:
  int total() const;
  void record(int n);
  void audit(const Account& a);

 private:
  mutable std::mutex m_;
  int total_ = 0;
};
