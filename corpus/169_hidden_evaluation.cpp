// Uttryck som utvärderas utan att stå i funktionens text: objektet i ett
// anrop av en statisk metod (STN-20), och standardargument och
// fältinitierare som en implicit konstruktor eller std-kod utvärderar (STN-30).

#include <optional>
#include <utility>
#include <vector>

struct Version {
  unsigned revision;
  // rules: STN-20
  // expect: stone
  static unsigned format() { return 7; }
};

// rules: STN-20
// expect: not-stone: side effect inside expression: ++
unsigned format_with_increment(unsigned& counter) { return Version{++counter}.format(); }

// rules: STN-20
// expect: stone
unsigned format_through_object(const Version& v) { return v.format(); }

unsigned current_setting = 0;

struct Setting {
  unsigned value = 0;
  // rules: STN-30
  // expect: stone
  explicit Setting(unsigned initial = current_setting) : value(initial) {}
};

struct Fixed {
  unsigned value = 0;
  // rules: STN-30
  // expect: stone
  explicit Fixed(unsigned initial = 5) : value(initial) {}
};

struct Snapshot {
  Setting setting;
};

struct Derived : Setting {};

struct Agg {
  unsigned v = current_setting;
};

struct Pair {
  int a = 1;
  int b = a + 1;
};

// rules: STN-30
// expect: not-stone: uses variable 'current_setting' with static storage
unsigned setting_via_member() {
  Snapshot snapshot;
  return snapshot.setting.value;
}

// rules: STN-30
// expect: not-stone: uses variable 'current_setting' with static storage
unsigned setting_via_base() {
  Derived d;
  return d.value;
}

// rules: STN-30
// expect: not-stone: uses variable 'current_setting' with static storage
unsigned setting_in_vector() {
  std::vector<Setting> v(3);
  return v[0].value;
}

// rules: STN-30
// expect: not-stone: uses variable 'current_setting' with static storage
unsigned setting_emplace_back() {
  std::vector<Setting> v;
  v.emplace_back();
  return v[0].value;
}

// rules: STN-30
// expect: not-stone: uses variable 'current_setting' with static storage
unsigned initializer_in_vector() {
  std::vector<Agg> v(3);
  return v[0].v;
}

// rules: STN-30
// expect: not-stone: uses variable 'current_setting' with static storage
unsigned initializer_in_optional() {
  std::optional<Agg> o;
  o.emplace();
  return o->v;
}

// rules: STN-30
// expect: stone: assuming
unsigned fixed_in_vector() {
  std::vector<Fixed> v(3);
  return v[0].value;
}

// rules: STN-30
// expect: stone: assuming
int own_fields_in_vector() {
  std::vector<Pair> v(3);
  return v[0].b;
}

// Konstruktioner utan eget uttryck: loopvariabeln och fångsten.
struct Reading {
  unsigned value;
  // rules: STN-30
  // expect: stone
  Reading(unsigned raw, unsigned bias = current_setting) : value(raw + bias) {}
};

struct Sample {
  unsigned value;
  // rules: STN-30
  // expect: stone
  explicit Sample(unsigned n) : value(n) {}
  // rules: STN-30
  // expect: stone
  Sample(const Sample& other, unsigned bias = current_setting) : value(other.value + bias) {}
};

// rules: STN-30
// expect: not-stone: uses variable 'current_setting' with static storage
unsigned range_sum(const unsigned (&samples)[2]) {
  unsigned sum = 0;
  for (Reading item : samples) sum += item.value;
  return sum;
}

// rules: STN-30
// expect: not-stone: uses variable 'current_setting' with static storage
unsigned capture_sample(const Sample& sample) {
  auto read = [sample] { return sample.value; };
  return read();
}

// Flytt och läsning i samma makro (STN-72): ordningen i makrot gäller.
struct Mark {
  unsigned value;
  // rules: STN-72
  // expect: stone
  Mark& operator=(Mark&& other) {
    value = other.value;
    other.value = 0;
    return *this;
  }
};

#define MOVE_AND_OBSERVE(source)   \
  mark = std::move(source.mark);   \
  observed = source.mark.value

#define OBSERVE_AND_MOVE(source)   \
  observed = source.mark.value;    \
  mark = std::move(source.mark)

struct Record {
  Mark mark;
  unsigned observed;
  // rules: STN-72
  // expect: not-stone: 'other.mark.value' is used after std::move(other.mark)
  Record& operator=(Record&& other) {
    MOVE_AND_OBSERVE(other);
    return *this;
  }
};

struct ReadFirst {
  Mark mark;
  unsigned observed;
  // rules: STN-72
  // expect: stone
  ReadFirst& operator=(ReadFirst&& other) {
    OBSERVE_AND_MOVE(other);
    return *this;
  }
};
