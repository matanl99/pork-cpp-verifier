"""Regression cases for opt-in local ownership. Parse only, never execute inputs."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1] / "examples/ownership"


def run(source, *flags):
    return subprocess.run([sys.argv[1], "--color=never", "--jobs=1", "--no-warnings",
                           "--trust", str(root / "scalar.trust"), *flags, str(root / source),
                           "--", "-std=c++23", "-Wno-mismatched-new-delete"],
                          text=True, capture_output=True, timeout=30)


def check(source, expected, *flags):
    result = run(source, *flags)
    if result.returncode:
        sys.exit(result.stderr)
    rows = dict(re.findall(r":\d+:\d+: (\w+): (.*)", result.stdout))
    for name, prefix in expected.items():
        if not rows.get(name, "").startswith(prefix):
            sys.exit(f"{name}: expected {prefix}\n{result.stdout}\n{result.stderr}")


reject = "not-stone: local ownership: "
check("scalar.cpp", {"pair_ok": "not-stone: new-expression"})
check("scalar.cpp", {
    "pair_ok": "stone",
    "missing": reject + "live owner",
    "twice": reject + "second delete",
    "overwrite": reject + "owner overwrite",
    "parameter": "not-stone: delete-expression",
    "array_form": "stone",
    "wrong_delete": reject + "delete requires",
}, "--local-owners")
result = run("scalar.cpp", "--local-owners", "--receipt-out=unused")
if not result.returncode or "--local-owners cannot" not in result.stderr:
    sys.exit("expected refusal with receipt output")
check("loans.cpp", {
    "copy_read": "stone",
    "reference_read": "stone",
    "copy_expired": reject + "released at line 20, used at line 21",
    "reference_expired": reject + "released at line 26, used at line 27",
    "delete_alias": reject + "delete requires",
}, "--local-owners")
check("branches.cpp", {
    "early_return": "stone",
    "missing_return": reject + "live owner at return on line 13",
    "duplicate": reject + "second delete at line 20",
    "both": "stone",
    "mixed_read": reject + "released at line 30, used at line 31",
    "mixed_exit": reject + "live owner at end",
}, "--local-owners")

# The opt-in does not replace the ordinary cross-unit allocation checks.
replacement = subprocess.run(
    [sys.argv[1], "--local-owners", "--jobs=1", "--color=never",
     str(root / "scalar.cpp"), str(root.parents[1] / "corpus/439_replaced_operator_new.cpp"),
     "--", "-std=c++23", "-Wno-mismatched-new-delete"],
    text=True, capture_output=True, timeout=30)
if replacement.returncode or not re.search(
        r"pair_ok: not-stone: calls non-stone 'operator (new|delete)'", replacement.stdout):
    sys.exit(replacement.stdout + replacement.stderr)

# A caller can request a summary before the visitor reaches its definition.
check("order.cpp", {"first": "stone", "later": "stone", "separate": reject + "live owner"},
      "--local-owners")

check("local.cpp", {"iterations": "stone", "skipped_cleanup": reject + "live owner"}, "--local-owners")
check("loops.cpp", {"zero": "stone", "paths": "stone", "broken": reject + "live owner",
                    "loop_ret": "stone", "loop_sum": "stone", "loop_break": reject + "live owner",
                    "loop_released": reject + "released", "loop_extra": reject + "expected scalar",
                    "retained": "not-stone"}, "--local-owners")
check("local.cpp", {"cleaned_exit": "stone", "exceptional_exit": reject + "live owner"}, "--local-owners")
check("unwind.cpp", {"released_throw": "stone", "handler_missing": reject,
                     "handler_both": reject + "live owner"}, "--local-owners")
dtor_error = reject + "requires a nonthrowing destructor"
check("objects.cpp", {"a7": "stone", "a7c": "stone", "aggregate": "stone",
                      "default_throw": dtor_error, "nested_throw": dtor_error}, "--local-owners")
check("objects.cpp", {"object_read": "stone", "object_expired": reject + "released",
                      "unsafe_destructor": dtor_error, "constructor_failure": "stone"}, "--local-owners")
check("objects.cpp", {"rejected_effect": "not-stone: calls non-stone"}, "--local-owners")
check("factory.cpp", {"create": "stone", "use_factory": "stone", "ignore_factory": "not-stone",
                      "borrowed_delete": "not-stone", "mixed": "not-stone"}, "--local-owners")
check("consume.cpp", {"dispose": "stone", "nested": "stone", "transfer": "stone",
                      "stack": "not-stone", "observe": "not-stone",
                      "repeated": "not-stone", "expired": reject + "released"}, "--local-owners")
check("lend.cpp", {"transfer": "stone", "local": "stone",
                   "returned": reject + "released at line 28, used at line 29",
                   "late": reject + "released at line 34, used at line 35",
                   "live": reject + "live owner at return on line 40",
                   "throws": reject + "lends the owner to 'checked_read', which may throw",
                   "freed_inside": "not-stone: calls non-stone 'sneaky'",
                   "undefined": reject + "lends the owner to 'declared_only', which may throw"}, "--local-owners")
check("direct.cpp", {"direct": "stone", "direct_new": "stone",
                     "throwing": reject + "call to 'create' requires an owner",
                     "half": reject + "call to 'create' requires an owner",
                     "leak": reject + "call to 'create' requires an owner",
                     "uninitialized": "not-stone: new-expression",
                     "after": reject + "call to 'create' requires an owner"}, "--local-owners")
check("forward.cpp", {"factory": "stone", "forward": "stone", "chain": "stone",
                      "second": reject, "conditional": "not-stone",
                      "accidental": reject + "call to 'forward -> drop'",
                      "lost": reject + "call to 'factory -> make_int'"}, "--local-owners")
check("entry.cpp", {"release": "stone", "early": "not-stone: throws something",
                    "safe": "stone", "local": "stone", "unsafe": reject + "argument may throw",
                    "before": reject + "call to"}, "--local-owners")
check("reset.cpp", {"repeat": "not-stone: local variable"})
check("reset.cpp", {"repeat": "stone", "overwrite": "not-stone: local variable",
                    "leaks": "not-stone: local variable"}, "--local-owners")
check("access.cpp", {"read_before": "stone", "empty": "not-stone: loans: passes 'x.ptr'",
                     "emptied": "not-stone: loans: passes 'x.ptr'",
                     "old": "not-stone: loans: changes 'x.ptr'",
                     "replaced": "not-stone: loans: changes 'x.ptr'",
                     "escaped": "not-stone: returns a reference",
                     "after_failure": reject + "handler may observe"}, "--local-owners")
check("moves.cpp", {"filled": "stone", "construct": "stone", "target": "stone",
                    "source": "not-stone: loans: passes", "moved_from": "not-stone: loans: passes",
                    "self": "not-stone: 'x' is used in the same call",
                    "from_empty": "stone", "borrowed": "not-stone: loans: changes",
                    "lost": "not-stone: local variable", "shared": "not-stone: local variable"},
      "--local-owners")
check("copies.cpp", {"copy_empty": "stone", "independent": "stone", "assign": "stone",
                     "copy_handler": reject + "handler may observe", "after_handler": reject + "handler may observe",
                     "empty_self": "not-stone: loans: passes",
                     "copy_read": "stone", "assign_read": "stone",
                     "maybe_copy": "not-stone: loans: passes", "maybe_assign": "not-stone: loans: passes",
                     "self_copy": "stone", "shallow": "not-stone: local variable",
                     "unsafe_copy": "not-stone: local variable"}, "--local-owners")
check("copies.cpp", {"copy_empty_read": "not-stone: loans: passes",
                     "assign_empty_read": "not-stone: loans: passes"}, "--local-owners")
check("arrays.cpp", {"dynamic": "not-stone: new-expression"})
check("arrays.cpp", {"zero": "stone", "dynamic": "stone",
                     "mismatch": reject + "delete requires", "interior": reject + "delete requires",
                     "wrong_transfer": reject + "call requires", "escape_array": "not-stone: new-expression"},
      "--local-owners")
check("elements.cpp", {"two": "stone", "stale": reject + "released at line",
                       "inner": reject + "delete requires", "old_ref": reject + "released at line"},
      "--local-owners")
check("counted.cpp", {"fill": "not-stone: new-expression"})
check("counted.cpp", {"fill": "stone", "sum": "stone", "count_up": "stone", "count_down": "stone",
                      "unchecked": "stone", "negative": "stone", "too_long": "stone", "dead_loan": "stone",
                      "live_reference": reject + "element written at line 60 while 'r' borrows",
                      "live_pointer": reject + "element written at line 68 while 'b' borrows",
                      "through_copy": reject + "unsupported statement", "through_address": reject + "unsupported statement",
                      "counter_written": reject + "unsupported statement in a counted loop",
                      "nested": reject + "unsupported statement in a counted loop",
                      "leaves": reject + "unsupported statement in a counted loop",
                      "postfix": reject + "unsupported loop", "in_outer_loop": reject + "unsupported loop",
                      "after_release": reject + "released at line 117", "scalar_owner": reject + "unsupported statement"},
      "--local-owners")
check("prefix.cpp", {"none": "stone", "complete": "stone", "failure": "stone", "middle": "stone",
                     "throwing_destructor": reject + "array requires", "borrowed_field": reject + "array requires",
                     "global_effect": "not-stone: calls non-stone 'Effect::~Effect'"}, "--local-owners")
check("moves.cpp", {"repeat_constructor": "stone", "repeat_assignment": "stone",
                    "read_empty_constructor": "not-stone: loans: passes 'y.ptr'"}, "--local-owners")
check("moves.cpp", {"assign_empty": "stone", "read_empty_assignment": "not-stone: loans: passes 'y.ptr'"},
      "--local-owners")
check("metadata.cpp", {"moved": "stone", "assigned": "stone",
                       "forgotten": "not-stone: 'a' is used after std::move(a) (move does not transfer field 'size_'"},
      "--trust", str(root.parents[1] / "corpus/160_owner_move.trust"))
check("array_move.cpp", {"self_assignment": "stone",
                         "repeat_constructor": "not-stone: loans: passes 'a.data_'",
                         "repeat_assignment": "not-stone: loans: passes 'a.data_'",
                         "array_move": "stone", "after_move": "not-stone: loans: passes 'a.data_'"},
      "--trust", str(root.parents[1] / "corpus/160_owner_move.trust"))
# Adding an unused swap makes emptiness part of the class protocol.
# The second transfer is valid, but its destination cannot be read.
with tempfile.TemporaryDirectory() as work:
    variant = Path(work) / "with_swap.cpp"
    original = (root / "array_move.cpp").read_text()
    swap = """  void swap(Storage& o) {
    std::swap(data_, o.data_);
    std::swap(n_, o.n_);
  }
"""
    variant.write_text(original.replace("  ~Storage()", swap + "  ~Storage()") + """
double read_after_repeat() {
  Storage a(2);
  Storage b(3);
  b = std::move(a);
  Storage c(4);
  c = std::move(a);
  return c.at(0);
}
""")
    check(variant, {"repeat_assignment": "stone",
                    "read_after_repeat": "not-stone: loans: passes 'c.data_'"},
          "--trust", str(root.parents[1] / "corpus/160_owner_move.trust"))

bad_region = "not-stone: local variable"
check("chains.cpp", {"many": bad_region})
check("chains.cpp", {"empty_chain": "stone", "one": "stone", "many": "stone: assuming operator delete, operator new",
                     "parameter": bad_region, "variable_argument": bad_region,
                     "two_roots": bad_region, "result": bad_region,
                     "lost_tail": bad_region, "duplicate": bad_region, "alias": bad_region, "late": bad_region},
      "--local-owners")
check("drain.cpp", {"repeated_clear": "stone", "interrupted": bad_region, "expired_link": bad_region},
      "--local-owners")
check("trees.cpp", {"leaves": "stone", "transfer_tree": "stone", "shared_child": bad_region,
                    "cycle": bad_region, "lost_child": bad_region}, "--local-owners")
check("linked.cpp", {"first_node": "stone", "last_node": "stone", "middle_node": "stone",
                     "stale_prev": bad_region, "free_prev": bad_region}, "--local-owners")
storage_flags = ("--local-owners", "--trust", str(root / "storage.trust"))
check("malloc.cpp", {"scalar": "not-stone: unsupported cast"})
check("malloc.cpp", {"scalar": "stone", "free_null": "stone", "mixed": reject + "delete cannot",
                     "twice": reject + "second free", "late": reject + "use after free",
                     "uninitialized": reject + "read before", "unchecked": reject + "requires a null",
                     "wrong_family": reject + "call requires"}, *storage_flags)
check("calloc.cpp", {"both": "stone", "dynamic_count": "stone", "zero_size": "stone",
                     "zero_read": reject + "unsupported C storage", "wrong_type": reject + "requires int",
                     "wrong_size": reject + "requires int", "interior_free": reject + "free requires",
                     "conditional": reject + "conditional free"}, *storage_flags)
check("realloc.cpp", {"grow": "stone", "overwrite": reject + "realloc must use a temporary",
                      "stale": reject + "retired allocation", "zero": reject + "realloc requires a positive",
                      "lost_failure": reject + "realloc failure", "uninitialized_tail": reject + "read before"},
      *storage_flags)
check("realloc.cpp", {"wrong_failure": reject + "realloc failure retains",
                      "shrink_and_grow": reject + "read before", "shrink_initialized": "stone"}, *storage_flags)
