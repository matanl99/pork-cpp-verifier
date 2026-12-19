// STN-88, STN-70: the object behind a std::shared_ptr is only read. A
// std::unique_ptr member of it (`p->part`, `(*p).part`) gives writable access
// through operator-> and operator* although the member is not const: those
// writes are rejected as through a const std::unique_ptr.
// std-trust: builtin
#include <memory>
#include <vector>

struct Part {
  int size = 0;
};

struct Machine {
  std::unique_ptr<Part> part;
  std::unique_ptr<std::vector<int>> log;
};

// rules: STN-88
// expect: not-stone: in an object of shared ownership (it holds an owner whose emptiness other owners would not see
void resize_part(std::shared_ptr<Machine> m) {
  if (m->part) m->part->size = 4;
}

// rules: STN-88
// expect: not-stone: in an object of shared ownership
void replace_part(std::shared_ptr<Machine> m) {
  if ((*m).part) *(*m).part = Part{5};
}

// rules: STN-88
// expect: not-stone: in an object of shared ownership
int grow_log(std::shared_ptr<Machine> m) {
  if (!m->log) return 0;
  m->log->push_back(1);
  return static_cast<int>(m->log->size());
}

// rules: STN-88
// expect: not-stone: in an object of shared ownership
int keep_writable(std::shared_ptr<Machine> m) {
  if (!m->part) return 0;
  Part& p = *m->part;
  p.size += 1;
  return p.size;
}

// rules: STN-88
// expect: stone: assuming
int part_size(const std::shared_ptr<Machine>& m) {
  return m->part ? m->part->size : 0;
}

// rules: STN-88
// expect: stone: assuming
int log_length(std::shared_ptr<Machine> m) {
  return m->log ? static_cast<int>(m->log->size()) : 0;
}
