// The loan model's checker: the state and the loans, liveness per field, outer objects that may be the same, the function's summary.
#include "Atomics.hpp"
#include "Intrinsics.hpp"
#include "VectorPlace.hpp"
#include "LibraryOrigin.hpp"
#include "LoanChecker.hpp"
#include "LoanLiveness.hpp"
#include "LockRegions.hpp"
#include "StdFunction.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>

using namespace clang;

namespace pork::localcheck {
const clang::FieldDecl* selfLockingMutexOf(const clang::CXXRecordDecl& decl);  // STN-238, LocalCheck.cpp
}

namespace pork::loancheck {

Reason LoanChecker::run(const CFG& cfg, AnalysisDeclContext& ac) {
  ac_ = &ac;
  types_.owningFields().allowReset = ownership_.reset();
  guards_ = regionGuards(fd_);
  fieldLiveness(cfg);
  std::function<bool(const Stmt*)> refLambda = [&](const Stmt* st) {
    if (st == nullptr) return false;
    if (const auto* le = dyn_cast<LambdaExpr>(st))
      for (const LambdaCapture& c : le->captures())
        if (c.capturesThis() || c.getCaptureKind() == LCK_ByRef) return true;
    return std::ranges::any_of(st->children(), refLambda);
  };
  trackViews_ = !refLambda(fd_.getBody());
  // STN-191: the conditions of the permitted loops over an array or data().
  loopConditions_ = arrayPositions(fd_.getBody(), fd_.getASTContext(),
                                   [](const FunctionDecl&, unsigned, unsigned) { return false; })
                        .loopConditions;
  std::function<void(const Stmt*)> memsets = [&](const Stmt* st) {
    if (st == nullptr) return;
    if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && wholeWrite(*c)) {
      std::function<void(const Stmt*)> part = [&](const Stmt* x) {
        if (x == nullptr) return;
        memsetParts_.insert(x);
        for (const Stmt* k : x->children()) part(k);
      };
      part(c->getArg(0));
      // memcpy: the source is a type without pointers (memcpyStmt); reading it carries no
      // loans.
      // STN-253: a span read as the source is a use of the span; the loan
      // model sees it.
      if (auto m = memcpyWhole(*c); m && !m->from && !m->fromVla) part(c->getArg(1));
    }
    // STN-255: a write into a buffer of bytes. The pointer arguments and
    // their conversions to void* are no loans of their own; the buffers,
    // positions and sizes inside them are read as they are.
    if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && !wholeWrite(*c))
      if (auto w = bufferWrite(*c)) {
        std::set<const Stmt*> keep;
        std::function<void(const Stmt*)> keepAll = [&](const Stmt* x) {
          if (x == nullptr) return;
          keep.insert(x);
          for (const Stmt* k : x->children()) keepAll(k);
        };
        // The position itself (`s.data() + k`, `*a + k`) is read as it is,
        // so that `*a` still requires a non-null a; only the conversions to
        // void* above it are skipped.
        keepAll(c->getArg(0)->IgnoreParenImpCasts());
        if (w->from) keepAll(c->getArg(1)->IgnoreParenImpCasts());
        std::function<void(const Stmt*)> part = [&](const Stmt* x) {
          if (x == nullptr || keep.contains(x)) return;
          memsetParts_.insert(x);
          for (const Stmt* k : x->children()) part(k);
        };
        part(c->getArg(0));
        part(c->getArg(1));  // &x: a whole object without pointers (bufferWriteStmt), or a buffer
      }
    // STN-273: a vector load at a position in a buffer. The casts above the
    // position are no loans of their own; the position (`s.data() + k`,
    // `&a[k]`) is read as it is, and the vector the load gives holds none.
    if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && intrinsicCall(*c, fd_.getASTContext()))
      if (auto mem = memoryIntrinsic(c->getDirectCallee()->getName()); mem && !mem->store && mem->pointer < c->getNumArgs())
        if (auto place = vectorPlace(c->getArg(mem->pointer), fd_.getASTContext())) {
          std::function<void(const Stmt*)> part = [&](const Stmt* x) {
            if (x == nullptr || x == place->position) return;
            memsetParts_.insert(x);
            for (const Stmt* k : x->children()) part(k);
          };
          part(c->getArg(mem->pointer));
        }
    for (const Stmt* k : st->children()) memsets(k);
  };
  memsets(fd_.getBody());
  State entry = parameters();
  // STN-89: in a constructor the fields are not constructed yet; in a destructor the object
  // may be moved from: nothing in *this is assumed non-empty. A constructor: only the parts
  // that may be empty (emptyParts), so that a summary does not say the whole object may be
  // empty afterwards.
  if (isa<CXXDestructorDecl>(&fd_)) entry.empty.insert(selfPlace());
  if (isa<CXXDestructorDecl>(&fd_)) entry.emptied.insert(selfPlace());
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_))
    for (const Place& p : emptyParts(selfPlace(), fd_.getASTContext().getCanonicalTagType(ctor->getParent())))
      entry.empty.insert(p), entry.emptied.insert(p);
  const auto* order = ac.getAnalysis<PostOrderCFGView>();
  tries_ = tryPaths(cfg);
  cfg_ = &cfg;
  std::map<const CFGBlock*, State, SrcLess> out;
  auto in = [&](const CFGBlock* b) {
    if (b == &cfg.getEntry()) return entry;
    State s;
    bool first = true;
    std::optional<unsigned> kb = assertKey(*b);
    std::optional<AssertEntry> entering;
    for (const CFGBlock::AdjacentBlock& p : b->preds())
      if (const CFGBlock* pb = p.getReachableBlock())
        if (auto it = out.find(pb); it != out.end()) {
          if (selfMoveEdge(*pb, *b)) continue;
          State e = it->second;
          refine(e, *pb, *b);
          // STN-130: out of an assert, or into one.
          std::optional<unsigned> kp = assertKey(*pb);
          if (kp && kp != kb) leaveAssert(e, *kp);
          if (kb && !touchesAssert(*pb, *kb)) {
            if (!entering) entering = AssertEntry{e.full, e.empty, e.nonEmpty, e.mayBeEnd};
            else {
              entering->mayBeEnd.insert(e.mayBeEnd.begin(), e.mayBeEnd.end());
              std::erase_if(entering->full, [&](const Place& f) { return !e.full.contains(f); });
              std::erase_if(entering->nonEmpty, [&](const Place& f) { return !e.nonEmpty.contains(f); });
              entering->empty.insert(e.empty.begin(), e.empty.end());
            }
          }
          for (const auto& [v, ids] : e) s[v].insert(ids.begin(), ids.end());
          s.joinOwner(e);
          s.empty.insert(e.empty.begin(), e.empty.end());
          s.mayBeEnd.insert(e.mayBeEnd.begin(), e.mayBeEnd.end());
          s.emptied.insert(e.emptied.begin(), e.emptied.end());
          s.outsideEmpty = s.outsideEmpty || e.outsideEmpty;
          s.externalEmpty = s.externalEmpty || e.externalEmpty;
          s.heldOutside.insert(e.heldOutside.begin(), e.heldOutside.end());
          if (first) s.atEnd = e.atEnd;
          else mergeAtEnd(s, e);
          if (first) s.full = e.full;
          else std::erase_if(s.full, [&](const Place& f) { return !e.full.contains(f); });
          if (first) s.nonEmpty = e.nonEmpty;
          else std::erase_if(s.nonEmpty, [&](const Place& f) { return !e.nonEmpty.contains(f); });
          if (first) s.backFull = e.backFull;
          else std::erase_if(s.backFull, [&](const Place& f) { return !e.backFull.contains(f); });
          if (first) s.elementsFull = e.elementsFull;
          else std::erase_if(s.elementsFull, [&](const Place& f) { return !e.elementsFull.contains(f); });
          if (first) s.holds = e.holds;
          else std::erase_if(s.holds, [&](const auto& h) { return !e.holds.contains(h); });
          if (first) s.sizeCap = e.sizeCap;
          else std::erase_if(s.sizeCap, [&](const auto& kv) {
            auto it = e.sizeCap.find(kv.first);
            return it == e.sizeCap.end() || it->second != kv.second;
          });
          first = false;
        }
    if (kb && entering) assertEntry_[*kb] = std::move(*entering);
    if (tries_.isDispatch(b)) {  // STN-175
      if (auto it = thrown_.find(b); it != thrown_.end()) {
        if (first) s = it->second;
        else join(s, it->second);
      }
      leaveTry(*b, s);
    }
    return s;
  };
  // The transfer is not monotone (a move empties a variable that an assignment fills again),
  // so the state may oscillate in a loop. After kJoinAfter rounds the new state is joined with
  // the old: more loans and more "may be empty", fewer "surely full". It can only grow in a
  // finite set (the loans' places are widened), so the loop ends, and it only gives more
  // errors.
  constexpr unsigned kJoinAfter = 8;
  unsigned round = 0;
  for (bool changed = true; changed; ++round) {
    changed = false;
    thrownChanged_ = false;
    for (const CFGBlock* b : *order) {
      State s = in(b);
      block(*b, s);
      if (round >= kJoinAfter)
        if (auto it = out.find(b); it != out.end()) {
#ifndef NDEBUG
          // The transfer should be monotone, and then the join changes nothing. If it
          // does, the fixpoint oscillates: an error in a transfer (such as a check
          // that aborted it, corpus 168). The release build joins and finishes; the
          // debug build (and the test suite) stops.
          State before = s;
          join(s, it->second);
          if (s != before) {
            llvm::errs() << "pork: internal error: the loan model's fixpoint oscillates in '"
                         << calleeName(&fd_) << "'\n";
            std::abort();
          }
#else
          join(s, it->second);
#endif
        }
      if (out[b] != s) {
        out[b] = std::move(s);
        changed = true;
      }
    }
    if (thrownChanged_) changed = true;  // STN-175: a try block got a new state
  }
  checking_ = true;
  record_.known = true;
  for (const CFGBlock* b : *order) {
    State s = in(b);
    block(*b, s);
    if (error_) break;
  }
  if (!error_) {
    // Value parameters are destroyed after the function: self-loans are checked here.
    State exit = in(&cfg.getExit());
    if (ownership_.owner() && exit.ownerLive)
      fail(nullptr, "local ownership: live owner at end of function");
    for (const ParmVarDecl* p : fd_.parameters())
      if (!error_) selfLoanOrder(*p, fd_.getBody(), exit);
  }
  if (!error_) recordExit(in(&cfg.getExit()));
  if (error_) record_.known = false;  // after the first error there are no effects
  return error_;
}

// --- State and loans -----------------------------------------------------
// Every loan in the state passes here: with widened places the loans are finitely many, so the
// fixpoint is also reached when a path grows at a spot that does not widen itself.
// `s` becomes at least as careful as `old`.
// atEnd after a join: the end on one path and the end or an element on
// every other (`for (it = a.end(); it != a.begin();) { --it; ... }`).
// Call before full is joined.
void LoanChecker::mergeAtEnd(State& s, const State& o) {
  std::set<Place> keep;
  for (const std::set<Place>* from : {static_cast<const std::set<Place>*>(&s.atEnd), &o.atEnd})
    for (const Place& p : *from)
      if ((s.atEnd.contains(p) || s.full.contains(p)) && (o.atEnd.contains(p) || o.full.contains(p)))
        keep.insert(p);
  s.atEnd = std::move(keep);
}

void LoanChecker::join(State& s, const State& old) {
  s.joinOwner(old);
  for (const auto& [v, ids] : old) s[v].insert(ids.begin(), ids.end());
  s.heldOutside.insert(old.heldOutside.begin(), old.heldOutside.end());
  s.empty.insert(old.empty.begin(), old.empty.end());
  s.mayBeEnd.insert(old.mayBeEnd.begin(), old.mayBeEnd.end());
  s.emptied.insert(old.emptied.begin(), old.emptied.end());
  mergeAtEnd(s, old);
  std::erase_if(s.full, [&](const Place& f) { return !old.full.contains(f); });
  std::erase_if(s.nonEmpty, [&](const Place& f) { return !old.nonEmpty.contains(f); });
  std::erase_if(s.backFull, [&](const Place& f) { return !old.backFull.contains(f); });
  std::erase_if(s.elementsFull, [&](const Place& f) { return !old.elementsFull.contains(f); });
  std::erase_if(s.holds, [&](const auto& h) { return !old.holds.contains(h); });
  std::erase_if(s.sizeCap, [&](const auto& kv) {
    auto it = old.sizeCap.find(kv.first);
    return it == old.sizeCap.end() || it->second != kv.second;
  });
  s.outsideEmpty = s.outsideEmpty || old.outsideEmpty;
  s.externalEmpty = s.externalEmpty || old.externalEmpty;
}

int LoanChecker::issue(Place p, bool exclusive, const std::vector<const FieldDecl*>& slot) {
  widen(p);
  auto key = std::make_tuple(p, exclusive, slot);
  if (auto it = loanIds_.find(key); it != loanIds_.end()) return it->second;
  loans_.push_back({p, exclusive, slot});
  return loanIds_[key] = static_cast<int>(loans_.size()) - 1;
}

std::set<int> LoanChecker::bind(const std::vector<PlaceRef>& refs) {
  std::set<int> ids;
  for (const PlaceRef& r : refs)
    ids.insert(r.loan >= 0 && loans_[r.loan].place == r.place && loans_[r.loan].slot == r.slot
                   ? r.loan
                   : issue(r.place, r.exclusive, r.slot));
  return ids;
}

State LoanChecker::parameters() {
  State s;
  for (const ParmVarDecl* p : fd_.parameters()) {
    QualType t = p->getType();
    if (t->isReferenceType()) {
      s[p] = {issue({rootOf(p, Root::referent), {}}, !t->getPointeeType().isConstQualified())};
    } else if (types_.loanBearing(t) && stdFunctionClass(t->getAsCXXRecordDecl()) == nullptr) {
      // What a loan-carrying value points to is outside the function.
      // STN-200 checks captures at the call that supplies a callback.
      bool exclusive = !t->isPointerType() || !t->getPointeeType().isConstQualified();
      // iterator parameters of one type point into one object.
      const ParmVarDecl* holder = iteratorGroup(fd_, p);
      s[p] = {issue({rootOf(holder != nullptr ? holder : p, Root::referent), {nullptr}}, exclusive)};
    }
  }
  return s;
}

void LoanChecker::fail(const Stmt* at, std::string why) {
  if (!checking_ || error_) return;
  // Implicit nodes (an array filler in `{}`) have no place: then no line.
  PresumedLoc loc = at ? sm_.getPresumedLoc(at->getBeginLoc()) : PresumedLoc();
  unsigned line = loc.isValid() ? loc.getLine() : 0;
  if (!waitNote_.empty())
    why += ": the wait on '" + waitNote_ + "' releases the lock, so other threads may change it (STN-266)";
  error_ = why + (line ? " (line " + std::to_string(line) + ")" : "");
}

// A change while v borrows: the lines of the change and of the use after it
// (changeUse) in place of the line of the change alone.
void LoanChecker::failChange(const Stmt* at, const std::string& why, const VarDecl* v) {
  std::string lines = changeUse(v, at);
  if (lines.empty()) return fail(at, why);
  if (!waitNote_.empty()) {  // STN-266: the note before the lines
    std::string note = std::exchange(waitNote_, std::string());
    fail(nullptr, why + ": the wait on '" + note + "' releases the lock, so other threads may change it (STN-266)" +
                      lines);
    waitNote_ = note;
    return;
  }
  fail(nullptr, why + lines);
}

unsigned LoanChecker::lineOf(SourceLocation l) const {
  PresumedLoc loc = l.isValid() ? sm_.getPresumedLoc(l) : PresumedLoc();
  return loc.isValid() ? loc.getLine() : 0;
}

// The reads of v in the body, in source order; a plain assignment to v is
// not a read.
std::vector<SourceLocation> LoanChecker::readsOf(const VarDecl* v) const {
  struct Reads : DynamicRecursiveASTVisitor {
    Reads() { ShouldVisitImplicitCode = true; }
    const VarDecl* v;
    std::set<const DeclRefExpr*> written;
    std::vector<const DeclRefExpr*> refs;
    bool VisitBinaryOperator(BinaryOperator* b) override {
      if (b->getOpcode() == BO_Assign)
        if (const auto* d = dyn_cast<DeclRefExpr>(b->getLHS()->IgnoreParens())) written.insert(d);
      return true;
    }
    // The defaulted assignment of a standard class replaces v whole.
    bool VisitCXXOperatorCallExpr(CXXOperatorCallExpr* oc) override {
      if (wholeValueAssignment(oc) != nullptr) written.insert(cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts()));
      return true;
    }
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if (d->getDecl() == v) refs.push_back(d);
      return true;
    }
  } reads;
  reads.v = v;
  if (fd_.getBody() != nullptr) reads.TraverseStmt(fd_.getBody());
  std::vector<SourceLocation> out;
  for (const DeclRefExpr* d : reads.refs)
    if (!reads.written.contains(d)) out.push_back(sm_.getExpansionLoc(d->getBeginLoc()));
  std::ranges::sort(out, [&](SourceLocation a, SourceLocation b) { return sm_.isBeforeInTranslationUnit(a, b); });
  return out;
}

// The first read of v after `after` in the source, or an invalid location.
SourceLocation LoanChecker::readAfter(const VarDecl* v, SourceLocation after) const {
  after = sm_.getExpansionLoc(after);
  for (SourceLocation at : readsOf(v))
    if (sm_.isBeforeInTranslationUnit(after, at)) return at;
  return {};
}

// For a place that goes out of scope at `trigger` while `v` still borrows
// it: " at line E<sep>'v' is used at line U". E is where the scope ends (the
// closing brace, the end of the statement); U is the first read of v after
// it in the source, if there is one; else, for a v whose destruction runs
// user code, "<sep>'v''s destructor may use it later"; else "<sep>it is
// used later".
std::string LoanChecker::scopeEndUse(const VarDecl* v, const Stmt* trigger, const char* sep) const {
  SourceLocation end;
  if (const auto* t = dyn_cast_or_null<CXXTryStmt>(trigger)) end = t->getTryBlock()->getRBracLoc();
  else if (trigger != nullptr) end = trigger->getEndLoc();
  unsigned endLine = lineOf(end);
  if (endLine == 0) return std::string(sep) + "it is used later";
  std::string out = " at line " + std::to_string(endLine) + sep;
  unsigned use = lineOf(readAfter(v, end));
  if (use != 0) return out + name(v) + " is used at line " + std::to_string(use);
  if (destroyedByUserCode(*v)) return out + name(v) + "'s destructor may use it later";
  return out + "it is used later";
}

// For a change at `at` while `v` borrows what it changes: " (changed at line
// C, used at line U)". U is the first read of v after the change in the
// source; when there is none, a read earlier in a loop around the change,
// which the next iteration reaches ("used at line U in the next
// iteration"); otherwise only the change's line. Empty when the change has
// no place in the source.
std::string LoanChecker::changeUse(const VarDecl* v, const Stmt* at) const {
  unsigned changed = at != nullptr ? lineOf(at->getBeginLoc()) : 0;
  if (changed == 0) return "";
  std::string out = " (changed at line " + std::to_string(changed);
  if (unsigned use = lineOf(readAfter(v, at->getEndLoc())); use != 0)
    return out + ", used at line " + std::to_string(use) + ")";
  // The outermost loop around the change: its next iteration runs the
  // reads before the change.
  SourceLocation from = sm_.getExpansionLoc(at->getBeginLoc());
  struct Loops : DynamicRecursiveASTVisitor {
    const SourceManager* sm;
    SourceLocation at;
    SourceLocation begin;
    bool visit(const Stmt* s) {
      SourceLocation b = sm->getExpansionLoc(s->getBeginLoc()), e = sm->getExpansionLoc(s->getEndLoc());
      if (b.isValid() && e.isValid() && sm->isBeforeInTranslationUnit(b, at) && !sm->isBeforeInTranslationUnit(e, at) &&
          (begin.isInvalid() || sm->isBeforeInTranslationUnit(b, begin)))
        begin = b;
      return true;
    }
    bool VisitForStmt(ForStmt* s) override { return visit(s); }
    bool VisitWhileStmt(WhileStmt* s) override { return visit(s); }
    bool VisitDoStmt(DoStmt* s) override { return visit(s); }
    bool VisitCXXForRangeStmt(CXXForRangeStmt* s) override { return visit(s); }
  } loops;
  loops.sm = &sm_;
  loops.at = from;
  if (fd_.getBody() != nullptr) loops.TraverseStmt(fd_.getBody());
  if (loops.begin.isValid())
    for (SourceLocation r : readsOf(v))
      if (!sm_.isBeforeInTranslationUnit(r, loops.begin) && sm_.isBeforeInTranslationUnit(r, from))
        return out + ", used at line " + std::to_string(lineOf(r)) + " in the next iteration)";
  return out + ")";
}

void LoanChecker::unsupported(const Expr* e, const char* what) {
  fail(e, std::string("cannot follow the loans of ") + what + " (" + e->getStmtClassName() + ")");
}

// The hidden variable in `auto [a, b] = e;` is named `[a, b]`.
std::string LoanChecker::declName(const NamedDecl& d) {
  const auto* dd = dyn_cast<DecompositionDecl>(&d);
  if (dd == nullptr) return d.getNameAsString();
  std::string out = "[";
  for (const BindingDecl* b : dd->bindings()) out += (out.size() > 1 ? ", " : "") + b->getNameAsString();
  return out + "]";
}

std::string LoanChecker::name(const VarDecl* v) const {
  if (isa<DecompositionDecl>(v)) return "'" + declName(*v) + "'";
  if (v->isImplicit() || v->getName().starts_with("__")) return "the range-for iterator";
  return "'" + v->getNameAsString() + "'";
}

// A field in a closure object has no name: the captured variable's name.
std::string LoanChecker::fieldName(const FieldDecl& f) {
  const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
  if (f.getDeclName().isEmpty() && rd != nullptr && rd->isLambda()) {
    llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
    FieldDecl* thisField = nullptr;
    rd->getCaptureFields(fields, thisField);
    if (&f == thisField) return "this";
    for (const auto& [v, fd] : fields)
      if (fd == &f) return v->getNameAsString();
  }
  return f.getNameAsString();
}

std::string LoanChecker::text(const Place& p) const {
  if (p.root.held && ((p.extra == 1 && p.path.empty()) ||
                      (p.extra == 0 && p.path.size() == 1 && !p.path.front())))
    if (const auto* param = dyn_cast_or_null<ParmVarDecl>(p.root.decl))
      if (const auto* view = singleTextView(rootClass(p.root)))
        return "characters viewed by " + param->getNameAsString() + "." + view->getNameAsString();
  std::string s;
  switch (p.root.kind) {
    case Root::object:
    case Root::referent:
    case Root::staticStorage:
      if (p.root == kOutside)
        s = "an object outside the function";
      else if (p.root.held)
        s = std::string("what ") + (p.root.decl == &fd_ ? "*this" : "'" + cast<NamedDecl>(p.root.decl)->getNameAsString() + "'") + " holds";
      else if (const auto* f = dyn_cast_or_null<FieldDecl>(p.root.decl))
        s = fieldName(*f);
      else if (const auto* nd = dyn_cast_or_null<NamedDecl>(p.root.decl))
        s = declName(*nd);
      else
        s = "a literal";
      break;
    case Root::self: s = "*this"; break;
    case Root::temporary:
    case Root::extended: s = "a temporary"; break;
    case Root::shared:
      s = "(the object behind a std::shared_ptr<" +
          (p.root.type != nullptr ? QualType(p.root.type, 0).getAsString(fd_.getASTContext().getPrintingPolicy()) : std::string("T")) + ">)";
      break;
  }
  // An anonymous struct or union member is no step of the spelling (`s.i`).
  for (const FieldDecl* f : p.path)
    if (f == nullptr) s += "[*]";
    else if (!f->isAnonymousStructOrUnion()) s += "." + fieldName(*f);
  // Saturated: unknown how many more levels.
  if (p.extra >= kMaxExtra) s += "[*]...";
  else
    for (unsigned i = 0; i < p.extra; ++i) s += "[*]";
  return s;
}

// --- liveness per field -----------------------------------------------
// Locals (not references) that are only mentioned as `v.f` (a field directly in v, not through a
// base or `->`), are never captured by a lambda, and whose every such use is an element in the
// CFG: for them liveness is followed per (v, f). Local pointers used only for direct p->f are
// also followed per field. Everything else (a copy of v, a call with v, `&v`, a method on v)
// makes v unsuitable: its loans then live as the whole object's.
void LoanChecker::fieldLiveness(const CFG& cfg) {
  struct Uses : DynamicRecursiveASTVisitor {
    Uses() { ShouldVisitImplicitCode = true; }
    const FunctionDecl* fd;
    std::map<const DeclRefExpr*, std::pair<const VarDecl*, const FieldDecl*>, SrcLess> viaField;
    std::map<const Stmt*, std::pair<const VarDecl*, const FieldDecl*>, SrcLess> members;
    std::vector<const DeclRefExpr*> refs;
    std::set<const VarDecl*, SrcLess> captured;
    bool VisitMemberExpr(MemberExpr* m) override {
      const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
      const Expr* base = m->getBase()->IgnoreParens();
      if (m->isArrow()) {
        const auto* load = dyn_cast<ImplicitCastExpr>(base);
        if (!load || load->getCastKind() != CK_LValueToRValue) return true;
        base = load->getSubExpr()->IgnoreParens();
      }
      const auto* d = dyn_cast<DeclRefExpr>(base);
      if (f == nullptr || d == nullptr) return true;
      if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) {
        if (isa<DecompositionDecl>(v)) return true;
        viaField[d] = {v, f};
        members[m] = {v, f};
      }
      return true;
    }
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      refs.push_back(d);
      return true;
    }
    bool VisitLambdaExpr(LambdaExpr* l) override {
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable())
          if (const auto* v = dyn_cast<VarDecl>(c.getCapturedVar())) captured.insert(v);
      return true;
    }
  } uses;
  uses.fd = &fd_;
  if (fd_.getBody() == nullptr) return;
  uses.TraverseStmt(fd_.getBody());
  std::set<const VarDecl*, SrcLess> bad = uses.captured;
  std::set<const VarDecl*, SrcLess> seen;
  for (const DeclRefExpr* d : uses.refs) {
    // A reference decomposition borrows the entire object, but each
    // use of a direct field binding only reads that particular field.
    if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) {
      const auto* dd = dyn_cast_or_null<DecompositionDecl>(b->getDecomposedDecl());
      if (!dd || !dd->getType()->isReferenceType()) continue;
      const auto* m = dyn_cast_or_null<MemberExpr>(b->getBinding());
      const auto* f = m ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
      if (!f || d->refersToEnclosingVariableOrCapture()) bad.insert(dd);
      else uses.members[d] = {dd, f};
      seen.insert(dd);
      continue;
    }
    const auto* v = dyn_cast<VarDecl>(d->getDecl());
    if (v == nullptr) continue;
    if (isa<DecompositionDecl>(v)) continue;  // implicit base of the binding expressions
    seen.insert(v);
    if (!uses.viaField.contains(d) || d->refersToEnclosingVariableOrCapture()) bad.insert(v);
  }
  // The uses that the CFG has as elements.
  std::map<const Stmt*, std::pair<const VarDecl*, const FieldDecl*>, SrcLess> gen;
  for (const CFGBlock* b : cfg)
    for (const CFGElement& e : *b)
      if (auto cs = e.getAs<CFGStmt>())
        if (auto it = uses.members.find(cs->getStmt()); it != uses.members.end()) gen[it->first] = it->second;
  for (const auto& [m, vf] : uses.members)
    if (!gen.contains(m)) bad.insert(vf.first);
  for (const VarDecl* v : seen) {
    if (bad.contains(v) || v->isImplicit() || isa<ParmVarDecl>(v) || !v->hasLocalStorage() ||
        v->getParentFunctionOrMethod() != &fd_ || destroyedByUserCode(*v)) continue;
    if (isa<DecompositionDecl>(v) ? v->getType()->isReferenceType() : !v->getType()->isReferenceType())
      fieldVars_.insert(v);
  }
  if (fieldVars_.empty()) return;
  // Backwards to a fixpoint: (v, f) is live after an element if v.f is used on some path after
  // it. Nothing kills (an assignment v.f = ... counts as a use): only more live, never fewer.
  using Set = std::set<std::pair<const VarDecl*, const FieldDecl*>, SrcLess>;
  std::map<const CFGBlock*, Set, SrcLess> in;
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : cfg) {
      Set cur;
      for (const CFGBlock::AdjacentBlock& sb : b->succs())
        if (const CFGBlock* succ = sb.getReachableBlock())
          if (auto it = in.find(succ); it != in.end()) cur.insert(it->second.begin(), it->second.end());
      for (auto e = b->rbegin(); e != b->rend(); ++e) {
        auto cs = e->getAs<CFGStmt>();
        if (!cs) continue;
        Set& after = fieldLiveAfter_[cs->getStmt()];
        after.insert(cur.begin(), cur.end());
        if (auto g = gen.find(cs->getStmt()); g != gen.end() && fieldVars_.contains(g->second.first))
          cur.insert(g->second);
      }
      Set& old = in[b];
      if (!std::includes(old.begin(), old.end(), cur.begin(), cur.end())) {
        old.insert(cur.begin(), cur.end());
        changed = true;
      }
    }
  }
}

// the loan `id` held by `v` lies in a field that is not used after `at`, and nothing else live
// holds v (a reference, a pointer into v).
bool LoanChecker::deadSlot(const VarDecl* v, int id, const Stmt* at, const State& s,
              const std::set<const VarDecl*, SrcLess>& live) const {
  const std::vector<const FieldDecl*>& slot = loans_[id].slot;
  if (slot.empty() || at == nullptr || !fieldVars_.contains(v)) return false;
  auto it = fieldLiveAfter_.find(at);
  if (it == fieldLiveAfter_.end() || it->second.contains({v, slot.front()})) return false;
  // LC10 (review 2026-12-04): v itself too: another field in v may point into v (`s.sp =
  // span(&s.sv, 1)`) and read the dead field.
  for (const VarDecl* w : live)
    if (auto st = s.find(w); st != s.end())
      for (int other : st->second)
        if (rootVar(loans_[other].place) == v) return false;
  if (auto st = s.find(v); st != s.end())
    for (int other : st->second)
      if (rootVar(loans_[other].place) == v) return false;
  return true;
}

// The variables live where `b` ends, for a block without statements (only
// ends of lifetimes, as where the branches of an if join before the end of
// the scope). A variable of a type with a trivial destructor that is not a
// reference is live where clang's liveness says so: going out of scope runs
// no code that could use what it borrows. Any other variable is live, as
// is everything borrowed by a live variable (as in liveAt).
std::set<const VarDecl*, SrcLess> LoanChecker::liveAtEndOf(const CFGBlock& b, const State& s) {
  if (!blockLiveDone_) {
    blockLiveDone_ = true;
    if (ac_ != nullptr) blockLive_ = LiveVariables::computeLiveness(*ac_, true);
  }
  std::set<const VarDecl*, SrcLess> live;
  for (const auto& [v, ids] : s) {
    QualType t = v->getType();
    bool plain = blockLive_ != nullptr && !t->isReferenceType() && t.isDestructedType() == QualType::DK_none &&
                 !destroyedByUserCode(*v);
    if (!plain || blockLive_->isLive(&b, v)) live.insert(v);
  }
  for (bool grew = true; grew;) {
    grew = false;
    for (const VarDecl* v : std::set<const VarDecl*, SrcLess>(live))
      if (auto st = s.find(v); st != s.end())
        for (int id : st->second)
          if (const VarDecl* r = rootVar(loans_[id].place)) grew = live.insert(r).second || grew;
  }
  return live;
}

// Variables that are live after `at`, including variables borrowed by a live variable (a
// reference to an iterator keeps the iterator alive).
std::set<const VarDecl*, SrcLess> LoanChecker::liveAt(const Stmt* at, const State& s) const {
  std::set<const VarDecl*, SrcLess> live;
  auto it = at ? live_.find(at) : live_.end();
  if (it == live_.end()) {
    for (const auto& [v, ids] : s) live.insert(v);  // unknown: everything is live
    return live;
  }
  live.insert(it->second.begin(), it->second.end());
  // An object whose destruction runs its own code uses its loans when it is destroyed (a
  // destructor may read them): it is live until it goes out of scope (removed from s at
  // CFGLifetimeEnds), a value parameter until after the function's locals.
  for (const auto& [v, ids] : s)
    if (!ids.empty() && destroyedByUserCode(*v)) live.insert(v);
  for (bool grew = true; grew;) {
    grew = false;
    for (const VarDecl* v : std::set<const VarDecl*, SrcLess>(live))
      if (auto st = s.find(v); st != s.end())
        for (int id : st->second)
          if (const VarDecl* r = rootVar(loans_[id].place)) grew = live.insert(r).second || grew;
  }
  return live;
}

// STN-96: after `move`, is the moved place assigned as a whole before
// `holder` (a pointer or reference to it) occurs again, on every path? The
// address stays valid over a move, and after the assignment a read through
// it sees the new value. Followed forward through the CFG as the move
// itself is: an exception before a statement in a try block goes to the
// handlers with the place still moved (STN-175). A whole assignment is the
// built-in `=`, or an `operator=` that is implicit, defaulted or std, to the
// moved path or to an object that contains it. Any occurrence of the holder
// before that counts as a read, also one in the assignment itself.
bool LoanChecker::assignedBeforeUse(const Stmt* move, const Place& moved, const VarDecl* holder,
                                    const State& s) const {
  const VarDecl* root = rootVar(moved);
  if (cfg_ == nullptr || root == nullptr || moved.extra != 0 || moved.via != nullptr) return false;
  if (isa<DecompositionDecl>(holder) || !(holder->getType()->isPointerType() || holder->getType()->isReferenceType()))
    return false;
  if (std::ranges::any_of(moved.path, [](const FieldDecl* f) { return f == nullptr; })) return false;
  // Something else that reaches the holder (a reference to the pointer, a
  // closure that captures it by reference) reads through it unseen.
  for (const auto& [w, ids] : s)
    if (w != holder)
      for (int id : ids)
        if (rootVar(loans_[id].place) == holder) return false;
  std::function<bool(const Stmt*)> mentions = [&](const Stmt* x) {
    if (x == nullptr) return false;
    if (const auto* dr = dyn_cast<DeclRefExpr>(x); dr != nullptr && dr->getDecl() == holder) return true;
    if (const auto* l = dyn_cast<LambdaExpr>(x); l != nullptr && mentions(l->getBody())) return true;
    return std::ranges::any_of(x->children(), mentions);
  };
  auto strip = [](const Expr* e) {
    for (;;) {
      e = e->IgnoreParens();
      const auto* ic = dyn_cast<ImplicitCastExpr>(e);
      if (ic == nullptr || ic->getCastKind() != CK_NoOp) return e;
      e = ic->getSubExpr();
    }
  };
  // `root`, or `root.f.g` with the fields a prefix of the moved path
  auto covers = [&](const Expr* lhs) {
    std::vector<const FieldDecl*> fields;
    const Expr* e = strip(lhs);
    while (const auto* me = dyn_cast<MemberExpr>(e)) {
      const auto* f = dyn_cast<FieldDecl>(me->getMemberDecl());
      if (f == nullptr || me->isArrow()) return false;
      fields.insert(fields.begin(), f);
      e = strip(me->getBase());
    }
    const auto* dr = dyn_cast<DeclRefExpr>(e);
    return dr != nullptr && dr->getDecl() == root && fields.size() <= moved.path.size() &&
           std::equal(fields.begin(), fields.end(), moved.path.begin());
  };
  auto assigns = [&](const Stmt* x) {
    if (const auto* bo = dyn_cast<BinaryOperator>(x)) return bo->getOpcode() == BO_Assign && covers(bo->getLHS());
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(x);
    if (oc == nullptr || oc->getOperator() != OO_Equal || oc->getNumArgs() != 2 || !covers(oc->getArg(0))) return false;
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    return md != nullptr && (pork::library::systemDeclaration(*md) || !md->isUserProvided());
  };
  std::vector<std::pair<const CFGBlock*, unsigned>> todo;
  for (const CFGBlock* b : *cfg_)
    for (unsigned i = 0; i < b->size(); ++i)
      if (auto cs = (*b)[i].getAs<CFGStmt>(); cs && cs->getStmt() == move) todo.push_back({b, i + 1});
  if (todo.empty()) return false;
  std::set<const CFGBlock*> visited;
  while (!todo.empty()) {
    auto [b, i] = todo.back();
    todo.pop_back();
    bool assigned = false;
    for (; i < b->size() && !assigned; ++i) {
      const Stmt* x = nullptr;
      if (auto cs = (*b)[i].getAs<CFGStmt>()) x = cs->getStmt();
      else if (auto ci = (*b)[i].getAs<CFGInitializer>()) x = ci->getInitializer()->getInit();
      if (x == nullptr) continue;
      if (const auto* ds = tries_.dispatches(x))
        for (const CFGBlock* d : *ds)
          if (visited.insert(d).second) todo.push_back({d, 0});
      if (mentions(x)) return false;
      // the variable declared anew (a loop body): the holder cannot reach it
      if (const auto* ds = dyn_cast<DeclStmt>(x); ds != nullptr && llvm::is_contained(ds->decls(), root)) assigned = true;
      else assigned = assigns(x);
    }
    if (assigned) continue;
    for (const CFGBlock::AdjacentBlock& succ : b->succs())
      if (const CFGBlock* n = succ.getReachableBlock(); n != nullptr && visited.insert(n).second) todo.push_back({n, 0});
  }
  return true;
}

// STN-68: vd borrows from itself. Which part of vd holds the loan is unknown, so along the
// loan's path every part that is destroyed after the borrowed one counts as a possible reader:
// at each level the fields before the step (fields are destroyed in reverse declaration order)
// and the bases (last). At a [*] step (element, optional, unique_ptr) the order is unknown: the
// element type must not run its own code on destruction. The class's own destructor runs before
// the fields.
void LoanChecker::selfLoanOrder(const VarDecl& vd, const Stmt* at, const State& s) {
  auto st = s.find(&vd);
  if (st == s.end() || vd.getType()->isReferenceType()) return;
  for (int id : st->second) {
    const Place& p = loans_[id].place;
    if (rootVar(p) != &vd || p.root.kind != Root::object) continue;
    QualType t = vd.getType();
    std::string by;
    for (const FieldDecl* step : p.path) {
      std::set<const Type*> seen;
      if (step == nullptr) {
        QualType e = elementType(t);
        if (e.isNull() ? userDestruction(t, seen) : userDestruction(e, seen)) by = "other parts of the element";
        if (!by.empty() || e.isNull()) break;
        t = e;
        continue;
      }
      const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
      if (rd == nullptr || !rd->hasDefinition()) break;
      rd = rd->getDefinition();
      for (const CXXBaseSpecifier& b : rd->bases())
        if (by.empty() && userDestruction(b.getType(), seen)) by = "a base of " + rd->getNameAsString();
      for (const FieldDecl* f : rd->fields()) {
        if (f == step || !by.empty()) break;
        if (!f->getType()->isReferenceType() && userDestruction(f->getType(), seen))
          by = "'" + f->getNameAsString() + "'";
      }
      if (!by.empty()) break;
      t = step->getType();
    }
    if (!by.empty())
      return fail(at, name(&vd) + " borrows its own '" + text(p) + "', which may be destroyed before " + by +
                          ", whose destructor may use it");
  }
}

// STN-68/83: a throw leaves the function. The CFG has no lifetime ends on that path; the locals
// in scope are destroyed in reverse declaration order and the value parameters after them. An
// object whose destruction runs its own code must not borrow anything that is destroyed before
// it.
void LoanChecker::unwinding(const Stmt* at, const State& s) {
  const SourceManager& sm = fd_.getASTContext().getSourceManager();
  for (const auto& [v, ids] : s) {
    if (ids.empty() || !destroyedByUserCode(*v)) continue;
    bool param = isa<ParmVarDecl>(v);
    for (int id : ids) {
      const VarDecl* x = rootVar(loans_[id].place);
      if (x == nullptr || x == v || !x->hasLocalStorage()) continue;
      bool before = param || (!isa<ParmVarDecl>(x) && sm.isBeforeInTranslationUnit(v->getLocation(), x->getLocation()));
      if (before)
        return fail(at, name(v) + " borrows '" + text(loans_[id].place) +
                            "', which is destroyed before it when the exception leaves the function");
    }
    selfLoanOrder(*v, at, s);
    if (error_) return;
  }
}

// The temporary whose lifetime the reference v extends, or nullptr. All temporaries in v's
// initializer whose lifetime v extends (also nested, `std::string_view(make_string())` in a
// range-for in C++23).
std::vector<Place> LoanChecker::extendedTemporaries(const VarDecl& v) {
  std::vector<Place> out;
  if (v.getInit() == nullptr) return out;
  struct Find : DynamicRecursiveASTVisitor {
    Find() { ShouldVisitImplicitCode = true; }
    const VarDecl* v;
    std::vector<Place>* out;
    bool VisitMaterializeTemporaryExpr(MaterializeTemporaryExpr* m) override {
      if (m->getExtendingDecl() == v) out->push_back(Place{rootOf(m, Root::extended), {}});
      return true;
    }
    bool TraverseLambdaExpr(LambdaExpr*) override { return true; }
  } find;
  find.v = &v;
  find.out = &out;
  find.TraverseStmt(const_cast<Expr*>(v.getInit()));
  return out;
}

const MaterializeTemporaryExpr* LoanChecker::extendedBy(const VarDecl& v) {
  const Expr* e = v.getInit();
  while (e != nullptr) {
    e = e->IgnoreParens();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return m->getExtendingDecl() == &v ? m : nullptr;
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_NoOp) e = c->getSubExpr();
    else return nullptr;
  }
  return nullptr;
}

// STN-68: does v's destruction run its own code? v is an object (also a value parameter) or a
// reference that extends a temporary's lifetime.
bool LoanChecker::destroyedByUserCode(const VarDecl& v) const {
  QualType t = v.getType();
  if (t->isReferenceType()) {
    if (extendedBy(v) == nullptr) return false;
    t = t.getNonReferenceType();
  }
  std::set<const Type*> seen;
  return userDestruction(t, seen);
}

// Own destructor in the type, in a field or a base, or in a type argument to a std template
// (optional<W>, vector<W>, unique_ptr<W>).
bool LoanChecker::userDestruction(QualType t, std::set<const Type*>& seen) const {
  t = t.getCanonicalType();
  if (const ArrayType* a = t->getAsArrayTypeUnsafe()) return userDestruction(a->getElementType(), seen);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || !seen.insert(t.getTypePtr()).second) return false;
  rd = rd->getDefinition();
  if (rd->hasTrivialDestructor()) return false;
  if (inStd(*rd)) {
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
        if (a.getKind() == TemplateArgument::Type && userDestruction(a.getAsType(), seen)) return true;
        if (a.getKind() == TemplateArgument::Pack)
          for (const TemplateArgument& p : a.pack_elements())
            if (p.getKind() == TemplateArgument::Type && userDestruction(p.getAsType(), seen)) return true;
      }
    return false;
  }
  if (const CXXDestructorDecl* d = rd->getDestructor(); d != nullptr && d->isUserProvided()) return true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (userDestruction(b.getType(), seen)) return true;
  for (const FieldDecl* f : rd->fields())
    if (!f->getType()->isReferenceType() && userDestruction(f->getType(), seen)) return true;
  return false;
}

// --- Outer objects that may be the same ----------------------------------
//
// The targets of the parameters and *this are assumed distinct (the caller has checked G3). The
// target of a reference member (context reference) has been checked by no one: it may be the
// same as, or a part of, every other outer object of a type that reaches it.
QualType LoanChecker::rootType(const Root& r) const {
  if (r.kind == Root::self) {
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_)) return md->getThisType()->getPointeeType();
    return {};
  }
  if (r.kind != Root::referent || r.held) return {};
  if (const auto* f = dyn_cast_or_null<FieldDecl>(r.decl)) {
    if (QualType target = portArrayTarget(f->getType()); !target.isNull()) return target;  // STN-51
    QualType t = f->getType().getNonReferenceType();
    return t->isPointerType() ? t->getPointeeType() : t;  // pointer field: what it points to
  }
  if (const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl)) {
    QualType t = p->getType();
    if (t->isReferenceType()) return t.getNonReferenceType();
    if (t->isPointerType()) return t->getPointeeType();
  }
  return {};
}

// The target of a reference member/pointer field, or something unknown outside: may be the same
// object as a parameter or *this.
bool LoanChecker::memberTarget(const Root& r) {
  return r.kind == Root::referent && (outsideUnknown(r) || isa_and_nonnull<FieldDecl>(r.decl));
}

// STN-155: the variable that a reference field in this lambda's closure captures by reference
// (the field's target is that variable, or what it is a reference to, in the frame where the
// lambda was created).
const VarDecl* LoanChecker::capturedVar(const Root& r) const {
  if (r.kind != Root::referent || r.held) return nullptr;
  const auto* f = dyn_cast_or_null<FieldDecl>(r.decl);
  const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
  if (f == nullptr || md == nullptr || !md->getParent()->isLambda() || f->getParent() != md->getParent())
    return nullptr;
  llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
  FieldDecl* thisField = nullptr;
  md->getParent()->getCaptureFields(fields, thisField);
  for (const auto& [decl, field] : fields)
    if (field == f) return dyn_cast<VarDecl>(decl);
  return nullptr;
}

// Are two captured variables surely different objects? Two variables that are not references are
// different if they are distinct. A reference parameter cannot be a variable created in its
// function (or in a lambda inside it) after the call: a local or value parameter there.
bool LoanChecker::distinctCaptures(const VarDecl& a, const VarDecl& b) {
  bool ra = a.getType()->isReferenceType(), rb = b.getType()->isReferenceType();
  if (!ra && !rb) return &a != &b;
  if (ra && rb) return false;
  const VarDecl& ref = ra ? a : b;
  const VarDecl& own = ra ? b : a;
  return isa<ParmVarDecl>(ref) && own.hasLocalStorage() && ref.getDeclContext()->Encloses(own.getDeclContext());
}

bool LoanChecker::mayAlias(const Root& a, const Root& b, bool ownBody) {
  if (a == b) return true;
  if (!external(a) || !external(b) || (!memberTarget(a) && !memberTarget(b))) return false;
  // Two reference captures of variables that are surely different objects; a captured variable
  // (not a reference) does not lie in the closure object (*this).
  const VarDecl* ca = capturedVar(a);
  const VarDecl* cb = capturedVar(b);
  if (ca != nullptr && cb != nullptr && distinctCaptures(*ca, *cb)) return false;
  if ((ca != nullptr && !ca->getType()->isReferenceType() && b.kind == Root::self) ||
      (cb != nullptr && !cb->getType()->isReferenceType() && a.kind == Root::self))
    return false;
  // STN-161: a context reference (STN-53) and an own parameter or *this. The caller may not
  // give an argument that reaches T together with an object whose context reference reaches T
  // (except when both only read, hiddenAlias): they are different objects, like two reference
  // parameters. Only when the parameter's type reaches T: an argument inside a T (`Player&`
  // when Game contains Player) is not caught by the caller's rule.
  // what a closure parameter captures by reference, and a parameter
  // or *this (or the closure itself): the caller counts the captures as
  // arguments of the call (STN-79), and its aliasing rule keeps a written
  // one apart from every other argument.
  if ((closureParamCapture(a) && (ownParameterOrSelf(b) || closureParamCapture(b))) ||
      (closureParamCapture(b) && ownParameterOrSelf(a)))
    return a == b;
  // STN-239: what a parameter or *this holds is an object of one of the
  // types its loan fields point to; it is the other object, or one of them
  // lies in the other, only when one of those types reaches the other's.
  if (a.held || b.held) {
    std::optional<std::set<const Type*>> sa = rootTypes(a), sb = rootTypes(b);
    if (!sa || !sb) return true;
    for (const Type* x : *sa)
      for (const Type* y : *sb)
        if (types_.reaches(QualType(x, 0), QualType(y, 0)) || types_.reaches(QualType(y, 0), QualType(x, 0)))
          return true;
    return false;
  }
  QualType ta = rootType(a), tb = rootType(b);
  if (ta.isNull() || tb.isNull()) return true;
  if ((contextReferent(a) && ownParameterOrSelf(b) && types_.reaches(tb, ta)) ||
      (contextReferent(b) && ownParameterOrSelf(a) && types_.reaches(ta, tb)))
    return false;
  // STN-172: the target of an observing pointer field, likewise: a caller
  // that passes the object with the field together with the object it points
  // to is rejected by its own aliasing rule (the object borrows its target).
  // Only for this function's own body: the check at a call (whether two
  // arguments may be one object) is what keeps the assumption true, so it
  // asks without it.
  if (ownBody && pointerFieldsDistinct() &&
      ((pointerFieldReferent(a) && ownParameterOrSelf(b) && types_.reaches(tb, ta)) ||
       (pointerFieldReferent(b) && ownParameterOrSelf(a) && types_.reaches(ta, tb))))
    return false;
  return types_.reaches(ta, tb) || types_.reaches(tb, ta);
}

// STN-239: the object types a root may name: rootType, or for what a
// parameter or *this holds, heldTypes of its type.
std::optional<std::set<const Type*>> LoanChecker::rootTypes(const Root& r) {
  if (!r.held) {
    QualType t = rootType(r);
    if (t.isNull()) return std::nullopt;
    return std::set<const Type*>{t.getCanonicalType().getUnqualifiedType().getTypePtr()};
  }
  QualType owner;
  if (r.decl == &fd_) {
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_)) owner = md->getThisType()->getPointeeType();
  } else if (const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl); p != nullptr && p->getDeclContext() == &fd_) {
    owner = p->getType().getNonReferenceType();
    if (p->getType()->isPointerType()) owner = p->getType()->getPointeeType();
  }
  if (owner.isNull()) return std::nullopt;
  return heldTypes(owner);
}

std::optional<std::set<const Type*>> LoanChecker::heldTypes(QualType t) {
  std::set<const Type*> out, seen;
  // No loan fields by type, yet the model names what it holds (an iterator
  // a call left there, a std::ranges::subrange of it): not known by type.
  if (!heldTypes(t, out, seen) || out.empty()) return std::nullopt;
  return out;
}

bool LoanChecker::heldTypes(QualType t, std::set<const Type*>& out, std::set<const Type*>& seen) {
  if (t.isNull()) return false;
  t = t.getCanonicalType().getUnqualifiedType();
  // A loan field: what it refers to. Its own loan fields are reached
  // through it, as other roots.
  auto target = [&](QualType p) {
    p = p.getCanonicalType().getUnqualifiedType();
    if (p->isVoidType() || p->isFunctionType() || p->isIncompleteType()) return false;
    out.insert(p.getTypePtr());
    return true;
  };
  if (t->isReferenceType()) return target(t.getNonReferenceType());
  if (t->isPointerType()) return target(t->getPointeeType());
  if (t->isMemberPointerType()) return false;
  if (const auto* a = t->getAsArrayTypeUnsafe()) return heldTypes(a->getElementType(), out, seen);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return t->isScalarType() || t->isVoidType();  // no loan fields
  if (!seen.insert(t.getTypePtr()).second) return true;
  if (!rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (!types_.loanBearing(t)) return true;  // holds nothing
  if (rd->isLambda() || rd->isUnion()) return false;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd)) {
    const std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (n == "std::reference_wrapper") {
      std::vector<QualType> args = typeArguments(*spec);
      return args.size() == 1 && target(args[0]);
    }
    // A container of the library (std::vector, std::array, std::optional,
    // a map): its elements are its parts.
    if (isGslOwner(rd) && pork::library::systemDeclaration(*rd)) {
      for (QualType a : typeArguments(*spec))
        if (!heldTypes(a, out, seen)) return false;
      return true;
    }
  }
  if (pork::library::systemDeclaration(*rd)) return false;  // a library type not followed
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!heldTypes(b.getType(), out, seen)) return false;
  for (const FieldDecl* f : rd->fields()) {
    // STN-106: an owning field's object is part of this one.
    if (f->getType()->isPointerType() && types_.owning(f)) {
      if (!heldTypes(f->getType()->getPointeeType(), out, seen)) return false;
      continue;
    }
    if (!heldTypes(f->getType(), out, seen)) return false;
  }
  return true;
}

// The target of a context reference: a reference field in a class (not a loan field, STN-158,
// and not a lambda's capture).
bool LoanChecker::contextReferent(const Root& r) {
  if (r.kind != Root::referent || r.held) return false;
  const auto* f = dyn_cast_or_null<FieldDecl>(r.decl);
  if (f == nullptr || !f->getType()->isLValueReferenceType() || loanField(f)) return false;
  const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
  return rd != nullptr && !rd->isLambda();
}

// The target of an observing pointer field (STN-172) of a class, not a
// lambda's capture. Taken to be distinct from the function's own reference
// parameters and *this, like a context reference (STN-161).
bool LoanChecker::pointerFieldReferent(const Root& r) {
  if (r.kind != Root::referent || r.held) return false;
  const auto* f = dyn_cast_or_null<FieldDecl>(r.decl);
  if (f == nullptr || !f->getType()->isPointerType() || observingField(f) == nullptr) return false;
  const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
  return rd != nullptr && !rd->isLambda() && !makesHolder(rd);
}

// Whether this function makes an object that may hold a C: a local or a
// value parameter, a temporary or any other prvalue of a type that reaches
// C. Its field may point to an object of the function (`Builder b(&v)`),
// which nothing at a call keeps apart, so the target is not distinct then.
bool LoanChecker::makesHolder(const CXXRecordDecl* c) {
  if (auto it = holderMade_.find(c); it != holderMade_.end()) return it->second;
  struct Finder : DynamicRecursiveASTVisitor {
    Finder() { ShouldVisitImplicitCode = true; ShouldVisitLambdaBody = true; }
    LoanChecker* self = nullptr;
    QualType cls;
    bool found = false;
    bool holds(QualType t) {
      if (t.isNull()) return false;
      t = t.getNonReferenceType();
      while (t->isPointerType()) t = t->getPointeeType();
      return t->isRecordType() && self->types_.reaches(t, cls);
    }
    bool VisitVarDecl(VarDecl* v) override {
      if (holds(v->getType())) found = true;
      return !found;
    }
    bool VisitExpr(Expr* e) override {
      // `this` and a pointer value name an object, they do not make one.
      if (e->isPRValue() && !e->isTypeDependent() && e->getType()->isRecordType() && holds(e->getType()))
        found = true;
      return !found;
    }
  } finder;
  finder.self = this;
  finder.cls = fd_.getASTContext().getCanonicalTagType(c);
  for (const ParmVarDecl* p : fd_.parameters())
    if (!p->getType()->isReferenceType() && finder.holds(p->getType())) finder.found = true;
  if (!finder.found && fd_.getBody() != nullptr) finder.TraverseStmt(fd_.getBody());
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_); ctor != nullptr && !finder.found)
    for (const CXXCtorInitializer* init : ctor->inits())
      if (init->getInit() != nullptr) finder.TraverseStmt(init->getInit());
  holderMade_[c] = finder.found;
  return finder.found;
}

// *this or the target of one of this function's parameters: here,
// the target of a reference capture of a lambda whose closure type
// is the type of a parameter of this function (not the lambda's own call
// operator).
bool LoanChecker::closureParamCapture(const Root& r) const {
  if (r.kind != Root::referent || r.held) return false;
  const auto* f = dyn_cast_or_null<FieldDecl>(r.decl);
  const auto* cls = f != nullptr ? dyn_cast<CXXRecordDecl>(f->getParent()) : nullptr;
  if (cls == nullptr || !cls->isLambda() || !f->getType()->isReferenceType()) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->getParent() == cls) return false;
  for (const ParmVarDecl* p : fd_.parameters())
    if (p->getType().getNonReferenceType()->getAsCXXRecordDecl() == cls) return true;
  return false;
}

bool LoanChecker::ownParameterOrSelf(const Root& r) const {
  if (r.kind == Root::self) return true;
  if (r.kind != Root::referent || r.held) return false;
  const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl);
  return p != nullptr && p->getDeclContext() == &fd_;
}

bool LoanChecker::mayOverlap(const Place& a, const Place& b, bool ownBody) {
  if (sharedOverlap(a, b)) return true;  // STN-236
  if (a.root.kind == Root::shared || b.root.kind == Root::shared) return false;
  if (a.root == b.root) return overlap(a, b);
  return mayAlias(a.root, b.root, ownBody);
}

// STN-172: the function's callers are checked by the aliasing rule at the
// call (not a virtual method, whose calls dispatch, nor a lambda's body).
bool LoanChecker::pointerFieldsDistinct() const {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
  return md == nullptr || (!md->isVirtual() && !md->getParent()->isLambda());
}

bool LoanChecker::owned(const Place& p) {
  for (const FieldDecl* f : p.path)
    if (f == nullptr) return true;
  return false;
}

// STN-236: the type of the object a root names, where the places are
// followed (the path of a place starts there); null when unknown.
QualType LoanChecker::placeRootType(const Root& r) const {
  if (r.held) return {};
  switch (r.kind) {
    case Root::shared: return r.type != nullptr ? QualType(r.type, 0) : QualType();
    case Root::self:
      if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_)) return md->getThisType()->getPointeeType();
      return {};
    case Root::temporary:
    case Root::extended:
      if (const auto* e = dyn_cast_or_null<Expr>(r.stmt)) return e->getType().getNonReferenceType();
      if (const auto* d = dyn_cast_or_null<ValueDecl>(r.decl)) return d->getType().getNonReferenceType();
      return {};
    case Root::object:
    case Root::referent:
    case Root::staticStorage:
      if (const auto* d = dyn_cast_or_null<ValueDecl>(r.decl)) {
        QualType t = d->getType().getNonReferenceType();
        if (r.kind == Root::referent && t->isPointerType()) t = t->getPointeeType();
        return t;
      }
      if (const auto* e = dyn_cast_or_null<Expr>(r.stmt)) return e->getType().getNonReferenceType();
      return {};
  }
  return {};
}

namespace {
// T of std::shared_ptr<T> (or a libstdc++ base of it), canonical and
// unqualified; null otherwise.
const Type* sharedElementOf(QualType t) {
  if (t.isNull()) return nullptr;
  const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || !stdSharedPtr(rd)) return nullptr;
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getTemplateArgs().size() == 0 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return nullptr;
  QualType el = spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
  // STN-238: a self-locking class is no shared place: its member functions
  // lock, and nothing of it leaves the lock.
  if (const CXXRecordDecl* e = el->getAsCXXRecordDecl(); e != nullptr && localcheck::selfLockingMutexOf(*e) != nullptr)
    return nullptr;
  // STN-265: nor is an atomic counter: its operations do not race.
  if (atomics::counterType(el)) return nullptr;
  return el.getTypePtr();
}

// Does a value of type t hold a std::shared_ptr in itself (fields, bases,
// template arguments, array elements)? What a pointer or reference in it
// refers to is not part of it.
bool mayHoldShared(QualType t, std::set<const Type*>& seen) {
  if (t.isNull()) return true;
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isReferenceType() || t->isPointerType()) return false;
  if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return mayHoldShared(a->getElementType(), seen);
  if (!seen.insert(t.getTypePtr()).second) return false;
  if (seen.size() > 4096) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return false;
  if (stdSharedPtr(rd)) return true;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
      if (a.getKind() == TemplateArgument::Type && mayHoldShared(a.getAsType(), seen)) return true;
      if (a.getKind() == TemplateArgument::Pack)
        for (const TemplateArgument& p : a.pack_elements())
          if (p.getKind() == TemplateArgument::Type && mayHoldShared(p.getAsType(), seen)) return true;
    }
  if (!rd->hasDefinition()) return false;
  for (const FieldDecl* f : rd->getDefinition()->fields())
    if (mayHoldShared(f->getType(), seen)) return true;
  for (const CXXBaseSpecifier& b : rd->getDefinition()->bases())
    if (mayHoldShared(b.getType(), seen)) return true;
  return false;
}
}  // namespace

bool mayHoldShared(QualType t) {
  std::set<const Type*> seen;
  return mayHoldShared(t, seen);
}

// STN-236: follow the types along the path; the last level of owned storage
// that is the object of a std::shared_ptr<T> starts the shared form. When a
// level's type is not known (an element of a container that is not a
// sequence, merged levels), and the type there may hold a shared owner, the
// place is all of the object of an unknown T.
std::optional<Place> LoanChecker::sharedForm(const Place& p) const {
  if (p.root.kind == Root::shared) return p;
  QualType t = placeRootType(p.root);
  if (t.isNull()) return std::nullopt;  // what an outside object holds: not followed (G3 at the callers)
  std::optional<Place> out;
  auto lost = [&]() -> std::optional<Place> {
    if (!mayHoldShared(t)) return out;
    Place any;
    any.root.kind = Root::shared;
    any.path = {nullptr};
    any.extra = kMaxExtra;
    return any;
  };
  // One level of owned storage under t: its element (value_type of a
  // container or std::optional, element_type of std::unique_ptr; anything
  // else, a std::pair in a map, is not followed).
  auto element = [&](QualType o) -> QualType {
    if (const auto* a = dyn_cast<ArrayType>(o.getNonReferenceType().getCanonicalType().getTypePtr()))
      return a->getElementType();
    QualType el = valueType(o);
    if (el.isNull())
      if (const CXXRecordDecl* rd = o.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
          rd != nullptr && rd->hasDefinition())
        for (const NamedDecl* d : lookupName(*rd->getDefinition(), "element_type"))
          if (const auto* td = dyn_cast<TypedefNameDecl>(d)) el = td->getUnderlyingType();
    return el.isNull() ? el : el.getNonReferenceType();
  };
  // Merged levels (extra) are further levels of owned storage at one [*] of
  // the path: the one that ended the path when they were merged (opened()),
  // not known here when the path has several.
  std::vector<std::size_t> nulls;
  for (std::size_t i = 0; i < p.path.size(); ++i)
    if (p.path[i] == nullptr) nulls.push_back(i);
  if (p.extra > 0 && (p.extra >= kMaxExtra || nulls.empty())) return lost();
  const QualType start = t;
  bool lostHere = false;
  auto walk = [&](std::size_t mergedAt) -> std::optional<Place> {
    std::optional<Place> found;
    QualType u = start;
    for (std::size_t i = 0; i < p.path.size(); ++i) {
      const FieldDecl* f = p.path[i];
      if (f != nullptr) {
        u = f->getType().getNonReferenceType();
        if (u->isPointerType()) u = u->getPointeeType();
        continue;
      }
      unsigned levels = 1 + (i == mergedAt ? p.extra : 0);
      for (unsigned k = 0; k < levels; ++k) {
        if (const Type* el = sharedElementOf(u)) {
          unsigned rest = levels - 1 - k;  // levels still to open inside the shared object
          Place in;
          in.root.kind = Root::shared;
          in.root.type = el;
          if (rest > 0) in.path.push_back(nullptr);
          in.path.insert(in.path.end(), p.path.begin() + static_cast<std::ptrdiff_t>(i + 1), p.path.end());
          in.extra = static_cast<unsigned char>(rest > 0 ? rest - 1 : 0);
          found = in;
          u = QualType(el, 0);
          continue;
        }
        QualType el = element(u);
        if (el.isNull()) {
          t = u;
          lostHere = true;
          return found;
        }
        u = el;
      }
    }
    return found;
  };
  if (p.extra == 0 || nulls.size() == 1) {
    out = walk(nulls.empty() ? p.path.size() : nulls.back());
    if (lostHere) return lost();
    return out;
  }
  // Several places the merged levels may be: one form when every reading
  // gives it; otherwise somewhere in the object of the shared T (or of any).
  std::optional<Place> first;
  bool same = true, any = false;
  unsigned readings = 0;
  const Type* type = nullptr;
  for (std::size_t j : nulls) {
    lostHere = false;
    std::optional<Place> f = walk(j);
    // A reading that opens a type with no elements (a scalar) is not the
    // path's; one that cannot follow a class is not known.
    if (lostHere && t->getAsCXXRecordDecl() == nullptr) continue;
    if (lostHere) {
      out = f;
      return lost();
    }
    if (f) {
      if (any && type != f->root.type) type = nullptr;
      else if (!any) type = f->root.type;
      any = true;
    }
    if (!readings++) first = f;
    else if (f != first) same = false;
  }
  if (readings == 0) {
    t = start;
    return lost();
  }
  if (!any) return std::nullopt;
  if (same) return first;
  Place in;
  in.root.kind = Root::shared;
  in.root.type = type;
  in.path.assign(1, nullptr);
  in.extra = kMaxExtra;
  return in;
}

bool LoanChecker::sharedOverlap(const Place& a, const Place& b) const {
  if (a.root.kind != Root::shared && b.root.kind != Root::shared && !owned(a) && !owned(b)) return false;
  std::optional<Place> sa = sharedForm(a), sb = sharedForm(b);
  if (!sa || !sb) return false;
  if (sa->root.type != nullptr && sb->root.type != nullptr && sa->root.type != sb->root.type) return false;
  Place x = *sa, y = *sb;
  x.root = y.root;
  return overlap(x, y);
}

bool LoanChecker::mayInvalidate(const Place& changed, const Place& loan) {
  // STN-236: the object behind a std::shared_ptr<T> is one place for every
  // owner of a T: a change through one reaches the loans through the others.
  if (std::optional<Place> sc = sharedForm(changed))
    if (std::optional<Place> sl = sharedForm(loan);
        sl && (sc->root.type == nullptr || sl->root.type == nullptr || sc->root.type == sl->root.type)) {
      Place x = *sc, y = *sl;
      x.root = y.root;
      x.via = y.via = nullptr;
      if (invalidates(x, y)) return true;
    }
  if (changed.root.kind == Root::shared || loan.root.kind == Root::shared) return false;
  if (changed.root == loan.root) return invalidates(changed, loan);
  if (holderOfViews(changed.root, loan.root)) return false;  // STN-193
  // STN-193: a scalar field (not an owning pointer, STN-106) owns no
  // storage: writing it frees nothing another object's loan points into.
  if (!changed.path.empty() && changed.path.back() != nullptr && changed.extra == 0 &&
      changed.path.back()->getType()->isScalarType() && !types_.owning(changed.path.back()))
    return false;
  return mayAlias(changed.root, loan.root) && owned(loan);
}

// A call that reaches a polymorphic object (a port, an interface): the unknown implementation
// may hold references to everything outside the function and change it. Loans in owned storage
// in outer objects die.
void LoanChecker::changeOutside(const Stmt* at, const State& s, const std::string& callee) {
  if (checking_) record_.known = false;  // unknown what the port changes
  if (!checking_ || error_) return;
  for (const VarDecl* v : liveAt(at, s)) {
    auto st = s.find(v);
    if (st == s.end()) continue;
    for (int id : st->second)
      if (futureLocal(v) && external(loans_[id].place.root))  // STN-192
        return fail(at, "calls '" + callee + "', which reaches a polymorphic object and may change '" +
                            text(loans_[id].place) + "' while the task of " + name(v) + " may read it (STN-192)");
    for (int id : st->second)
      if (external(loans_[id].place.root) && owned(loans_[id].place))
        return failChange(at, "calls '" + callee + "', which reaches a polymorphic object and may change '" +
                                  text(loans_[id].place) + "' while " + name(v) + " borrows it and is used later", v);
  }
}

// --- The summary of this function --------------------------------------
// The place's slot in the summary: 0 = *this, i+1 = parameter i, -1 = absolute, nullopt = local
// (no effect outside), -2 = unknown.
std::optional<int> LoanChecker::slotOf(const Root& r) const {
  switch (r.kind) {
    case Root::self: return 0;
    case Root::referent:
      if (outsideUnknown(r) || isa_and_nonnull<FieldDecl>(r.decl)) return -1;
      if (const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl))
        for (unsigned i = 0; i < fd_.getNumParams(); ++i)
          if (fd_.getParamDecl(i) == p) return static_cast<int>(i) + 1;
      return -2;
    case Root::staticStorage: return -1;
    case Root::shared: return -1;
    case Root::temporary:
    case Root::extended: return std::nullopt;
    case Root::object:
      // An own local variable or value parameter; a captured variable from an enclosing
      // function (lambda body) is unknown.
      if (const auto* vd = dyn_cast_or_null<VarDecl>(r.decl); vd && vd->getParentFunctionOrMethod() == &fd_)
        return std::nullopt;
      return -2;
  }
  return -2;
}

// A path that continues through a pointer-like field describes what that field points to, not
// something the object owns: it cannot be expressed in the summary.
bool LoanChecker::throughPointerField(const Path& path) const {
  for (std::size_t i = 0; i + 1 < path.size(); ++i) {
    const FieldDecl* f = path[i];
    if (f == nullptr) continue;
    QualType t = f->getType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    // STN-106: an owning field points to storage that the object owns.
    if ((t->isPointerType() && !types_.owning(f)) || (rd != nullptr && (isGslPointer(rd) || rd->isLambda())))
      return true;
  }
  return false;
}

void LoanChecker::recordWrite(const Place& p, unsigned char keeps) {
  if (std::optional<Place> sf = sharedForm(p)) {  // STN-236
    if (sf->root.type == nullptr) record_.known = false;
    else record_.sharedWrites.insert(*sf);
  }
  if (p.root.kind == Root::shared) return;
  if (p.root.held && p.root.decl != nullptr) {
    if (std::optional<int> held = holderSlot(p.root)) record_.heldWrites.insert({static_cast<unsigned>(*held), relPath(p)});
    else record_.known = false;
    return;
  }
  std::optional<int> slot = slotOf(p.root);
  if (!slot) return;
  if (throughPointerField(p.path)) {
    record_.known = false;
    return;
  }
  if (*slot == -2) record_.known = false;
  else if (*slot == -1) record_.addAbsoluteWrite(absolute(p), keeps);
  else record_.addWrite(static_cast<unsigned>(*slot), p.path, keeps);
}

// A loan in the summary's form (relative to a place, or absolute).
std::optional<Summary::Ret> LoanChecker::summaryRef(const PlaceRef& r) const {
  if (r.place.root.held) {
    // The place `slot` holds: the path starts with [*] (what the loan fields point to).
    std::optional<int> slot = holderSlot(r.place.root);
    if (!slot) return std::nullopt;
    return Summary::Ret{*slot, {{}, relPath(r.place)}, r.exclusive, true};
  }
  std::optional<int> slot = slotOf(r.place.root);
  if (!slot || *slot == -2 || throughPointerField(r.place.path)) return std::nullopt;
  // Merged levels (extra) are stored as [*] steps: at the caller they are several levels of
  // owned storage, and the container is unknown (STN-77).
  Place rel{{}, r.place.path};
  for (unsigned i = 0; i < r.place.extra; ++i) rel.path.push_back(nullptr);
  // LC12 (review 2026-12-04): a binding through the callee's local reference (`auto& r =
  // game_.rows[i_]`) means nothing at the caller: two calls are not the same binding.
  Place whole = r.place;
  whole.via = nullptr;
  whole.viaDepth = 0;
  whole.viaExtra = 0;
  return Summary::Ret{*slot, *slot == -1 ? whole : rel, r.exclusive};
}

// The place of the object that holds the loans in a held root.
std::optional<int> LoanChecker::holderSlot(const Root& r) const {
  if (r.decl == &fd_) return 0;
  for (unsigned i = 0; i < fd_.getNumParams(); ++i)
    if (fd_.getParamDecl(i) == r.decl) return static_cast<int>(i) + 1;
  return std::nullopt;
}

void LoanChecker::recordReturns(const std::vector<PlaceRef>& refs) {
  for (const PlaceRef& r : refs) {
    if (std::optional<Summary::Ret> ret = summaryRef(r)) record_.returns.insert(*ret);
    else record_.known = false;
  }
}

// STN-93: a loan is stored in a parameter or in *this.
void LoanChecker::recordStores(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs) {
  for (const PlaceRef& t : target) {
    std::optional<int> slot = slotOf(t.place.root);
    if (!slot || *slot < 0 || throughPointerField(t.place.path) || t.place.extra != 0) {
      record_.known = false;
      return;
    }
    for (const PlaceRef& r : refs) {
      std::optional<Summary::Ret> src = summaryRef(r);
      if (!src) {
        record_.known = false;
        return;
      }
      record_.stores.insert({static_cast<unsigned>(*slot), t.place.path, *src});
    }
  }
}

// A loan in what an element owns (two levels of owned storage under `p`: v[*][*], what a
// unique_ptr in v points to). `p` is the container (v) or its element (v[*], through an
// iterator). Here the loan must surely lie under the element (uncertainty gives a loan that does
// not survive): the loan reaches the element without an earlier [*], and the next step is
// another [*] or a merged level.
bool LoanChecker::belowElement(const Place& p, const Place& loan) {
  Place element = !p.path.empty() && p.path.back() == nullptr ? p : opened(p);
  std::size_t n = element.path.size();
  if (element.extra != 0 || !overlap(element, loan) || loan.path.size() < n || loan.path[n - 1] != nullptr)
    return false;
  for (std::size_t i = 0; i + 1 < n; ++i)
    if (loan.path[i] == nullptr) return false;
  if (loan.path.size() == n || loan.path[n] == nullptr) return loan.path.size() > n || loan.extra >= 1;
  // Fields after the element (`v[0]->value`: v[*].value extra 1). A merged level is only
  // counted up when the path ends with [*] (opened), and steps are always added after it, so
  // when only fields follow it sits at the element's [*]: the loan lies in what the element
  // owns (v[*][*].value).
  for (std::size_t i = n; i < loan.path.size(); ++i)
    if (loan.path[i] == nullptr) return false;
  return loan.extra >= 1;
}

// STN-95: a reference or pointer to something that carries no loans (an element, not an
// iterator) holds an address, not a position.
bool LoanChecker::holdsAddress(const VarDecl* v) {
  QualType t = v->getType();
  if (!t->isReferenceType() && !t->isPointerType()) return false;
  return !types_.loanBearing(t->getPointeeType());
}

void LoanChecker::change(const Place& p, const Stmt* at, const State& s, bool keepsPointees,
            bool keepsAddresses) {
  changeKeeping(p, at, s, (keepsPointees ? kKeepsPointees : 0) | (keepsAddresses ? kKeepsAddresses : 0));
}

// G2: the place is changed, the one way in for every write. `keeps` (bits): kKeepsPointees: the
// elements (unique_ptr) keep their values and can only be moved to new storage (STN-91), so what
// they own lives. kKeepsAddresses (STN-95): the elements are not moved at all, so loans that a
// local reference or pointer holds live; loans held outside the function, or by iterators and
// objects, die. kKeepsPositions: no loan into the place ends (std::set::insert). Whatever the
// bits, the place is written: the summary records it, what knew it empty forgets it, and a task
// that may read it (STN-192) or a lambda writing through shared ownership (STN-236) is rejected;
// only the check of loans that end depends on them.
void LoanChecker::changeKeeping(const Place& p, const Stmt* at, const State& s, unsigned char keeps) {
  const bool keepsPointees = (keeps & kKeepsPointees) != 0;
  const bool keepsAddresses = (keeps & kKeepsAddresses) != 0;
  const bool endsLoans = (keeps & kKeepsPositions) == 0;
  changed_.push_back(p);  // a change forgets that the place is not empty
  if (checking_) recordWrite(p, keeps);
  if (!checking_ || error_) return;
  // STN-236: a lambda's body does not write the object behind a
  // std::shared_ptr: a lambda may run where its caller holds loans into it
  // that the loan model does not see (an algorithm's element, a task).
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->getParent()->isLambda())
    if (std::optional<Place> sf = sharedForm(p))
      return fail(at, "changes '" + text(*sf) + "' in a lambda: only a function writes through shared ownership (STN-236)");
  for (const auto& [id, holder] : s.heldOutside)
    if (((endsLoans && mayInvalidate(p, loans_[id].place) &&
          !(keepsPointees && loans_[id].place.root == p.root && belowElement(p, loans_[id].place)) &&
          // scalars an object holds are not its own fields.
          !(heldScalars(loans_[id].place.root, p.root) && !p.root.held)) ||
         endsUnionMember(p, loans_[id].place)))
      return fail(at, "changes '" + text(p) + "' while '" + text(holder) + "' holds a loan of '" +
                          text(loans_[id].place) + "', which outlives the function");
  std::set<const VarDecl*, SrcLess> live = liveAt(at, s);
  for (const VarDecl* v : live) {
    if (v == consumed_) continue;  // overwritten by the call's result
    auto st = s.find(v);
    if (st == s.end()) continue;
    // STN-268: the store ends a borrowed member of a union, whatever it keeps.
    for (int id : st->second)
      if (endsUnionMember(p, loans_[id].place) && !deadSlot(v, id, at, s, live))
        return failChange(at, "changes '" + text(p) + "' while " + name(v) + " borrows '" +
                                  text(loans_[id].place) + "' and is used later", v);
    if (keepsAddresses && holdsAddress(v)) continue;
    // STN-192: the task of a future reads what it borrows in another
    // thread: any write to it races, not only one that invalidates.
    // STN-265: not an atomic counter, whose operations do not race.
    const VarDecl* changedVar = p.path.empty() ? rootVar(p) : nullptr;
    if (futureLocal(v) && (changedVar == nullptr || !atomics::counterType(changedVar->getType())))
      for (int id : st->second)
        if (mayOverlap(p, loans_[id].place))
          return fail(at, "changes '" + text(p) + "' while the task of " + name(v) + " may read '" +
                              text(loans_[id].place) + "' (" +
                              (loans_[id].place.root.kind == Root::shared ? "STN-237" : "STN-192") + ")");
    for (int id : st->second)
      if (endsLoans && mayInvalidate(p, loans_[id].place) && !deadSlot(v, id, at, s, live) &&
          !(keepsPointees && loans_[id].place.root == p.root && belowElement(p, loans_[id].place))) {
        // A loan into the object itself is a plain change of it.
        if (!portCall_.empty() && !(loans_[id].place.root == p.root))
          return failChange(at, "calls '" + portCall_ + "' on '" + text(p) +
                                    "', which reaches a polymorphic object and may change '" +
                                    text(loans_[id].place) + "' while " + name(v) + " borrows it and is used later", v);
        return failChange(at, "changes '" + text(p) + "' while " + name(v) + " borrows '" +
                                  text(loans_[id].place) + "' and is used later", v);
      }
  }
}

void LoanChecker::change(const std::vector<PlaceRef>& refs, const Stmt* at, const State& s) {
  for (const PlaceRef& r : refs) change(r.place, at, s);
}

// STN-129: the elements of a std::array<T, N> or T[N] live as long as the array, so a change of
// the array is a change of the elements (like `a[0] = x`). The change of `p` (of type t) is
// split into what can actually change: the elements in arrays, the fields in a class without
// bases that is not a union, down to everything else (owners, scalars, unknown), which changes
// as a whole. Only where an array exists; otherwise, and when extra has already merged levels,
// it is p itself.
bool LoanChecker::fixedArray(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (isa<ConstantArrayType>(t.getTypePtr())) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  return rd != nullptr && fixedSize(*rd);
}

bool LoanChecker::splitsByFields(const CXXRecordDecl* rd) {
  return rd != nullptr && rd->hasDefinition() && !rd->isUnion() && !rd->isLambda() && rd->getNumBases() == 0 &&
         rd->getNumVBases() == 0 && !library::inStdNamespace(*rd);
}

bool LoanChecker::holdsFixedArray(QualType t, unsigned depth) {
  t = t.getNonReferenceType().getCanonicalType();
  if (fixedArray(t)) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (depth > 8 || !splitsByFields(rd)) return false;
  for (const FieldDecl* f : rd->getDefinition()->fields())
    if (holdsFixedArray(f->getType(), depth + 1)) return true;
  return false;
}

QualType LoanChecker::arrayElement(QualType t) const {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* a = fd_.getASTContext().getAsConstantArrayType(t)) return a->getElementType();
  return elementType(t);
}

void LoanChecker::changedParts(const Place& p, QualType t, std::vector<Place>& out, unsigned depth) const {
  t = t.getNonReferenceType();
  if (t.isNull() || p.extra != 0 || depth > 8 || !holdsFixedArray(t)) {
    out.push_back(p);
    return;
  }
  if (fixedArray(t)) {
    QualType el = arrayElement(t);
    if (el.isNull()) {
      out.push_back(p);
      return;
    }
    changedParts(opened(p), el, out, depth + 1);
    return;
  }
  for (const FieldDecl* f : t.getCanonicalType()->getAsCXXRecordDecl()->getDefinition()->fields()) {
    Place q = p;
    q.path.push_back(f);
    changedParts(q, f->getType(), out, depth + 1);
  }
}

// The change of an expression of type t (STN-129).
void LoanChecker::changeParts(const Place& p, QualType t, const Stmt* at, const State& s) {
  std::vector<Place> parts;
  changedParts(p, t, parts);
  for (const Place& q : parts) {
    change(q, at, s);
    if (error_) return;
  }
}

}  // namespace pork::loancheck
