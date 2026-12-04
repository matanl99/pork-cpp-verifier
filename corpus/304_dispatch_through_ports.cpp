// STN-166: ett argument till ett dispatchande anrop prövas också mot de
// kontextreferenser som implementationen kan nå genom sina portar
// (granskning 2026-12-04, C3).
struct Text {
  int len;
};
struct Doc {
  Text title;
};
struct ISink {
  virtual void put(const Text& t) = 0;
  // rules: STN-166
  // expect: stone
  virtual ~ISink() = default;
};
struct IEcho {
  virtual int echo(const Text& t) = 0;
  // rules: STN-166
  // expect: stone
  virtual ~IEcho() = default;
};
struct DocSink final : ISink {
  Doc& doc_;
  // rules: STN-166
  // expect: stone
  explicit DocSink(Doc& d) : doc_(d) {}
  // rules: STN-166
  // expect: stone
  void put(const Text& t) override { doc_.title.len = t.len; }
};
struct Fwd final : IEcho {
  ISink& sink_;
  int n;
  // rules: STN-166
  // expect: stone
  explicit Fwd(ISink& s) : sink_(s), n(0) {}
  // rules: STN-166
  // expect: stone: assuming dispatch ISink::put
  int echo(const Text& t) override {
    int before = t.len;
    sink_.put(Text{1});
    n = t.len - before;
    return n;
  }
};

// rules: STN-166
// expect: not-stone: argument 't' may refer to the same object as reference field 'DocSink::doc_', reachable through the ports of the implementation 'Fwd::echo'
int caller(IEcho& e, const Text& t) { return e.echo(t); }

// rules: STN-55
// expect: not-stone: argument 't' may refer to the same object as reference field 'DocSink::doc_' of the implementation 'DocSink::put'
void send(ISink& s, const Text& t) { s.put(t); }

// Ett argument som ingen kontextreferens når: godtas.
// rules: STN-166
// expect: stone: assuming dispatch IEcho::echo, dispatch ISink::put
int caller_local(IEcho& e) {
  Text t{3};
  return e.echo(t);
}

// Eget fält av en typ som ingen kontextreferens når, men implementationen har
// en port och kan anropa tillbaka (STN-55).
struct Score {
  int v;
};
struct IKeep {
  // rules: STN-55
  // expect: stone
  virtual ~IKeep() = default;
  virtual void keep(const Score& s) = 0;
};
struct Keeper final : IKeep {
  ISink& sink_;
  Score last;
  // rules: STN-55
  // expect: stone
  explicit Keeper(ISink& s) : sink_(s), last{0} {}
  // rules: STN-55
  // expect: stone: assuming dispatch ISink::put
  void keep(const Score& s) override {
    sink_.put(Text{last.v});
    last = s;
  }
};

// rules: STN-55
// expect: not-stone: argument 's' may refer to a field of the implementation 'Keeper::keep' (it has ports and may call back)
void keep_it(IKeep& k, const Score& s) { k.keep(s); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"DocSink::DocSink", [] { Doc d{{0}}; DocSink s(d); return 0; }},
    {"DocSink::put", [] { Doc d{{0}}; DocSink s(d); s.put(Text{2}); return d.title.len == 2 ? 0 : 1; }},
    {"Fwd::Fwd", [] { Doc d{{0}}; DocSink s(d); Fwd f(s); return f.n; }},
    {"Fwd::echo", [] { Doc d{{0}}; DocSink s(d); Fwd f(s); return f.echo(Text{5}); }},
    {"Keeper::Keeper", [] { Doc d{{0}}; DocSink s(d); Keeper k(s); return k.last.v; }},
    {"Keeper::keep", [] { Doc d{{0}}; DocSink s(d); Keeper k(s); k.keep(Score{2}); return k.last.v == 2 ? 0 : 1; }},
    {"caller_local", [] { Doc d{{0}}; DocSink s(d); Fwd f(s); return caller_local(f); }})
#endif
