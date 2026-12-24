"""app/contract_proof.py: an unbounded proof holds, its mutants fail, and an empty proof is refused."""
import importlib.util
import os
from pathlib import Path
import tempfile

spec = importlib.util.spec_from_file_location(
    "contract_proof", Path(__file__).resolve().parents[1] / "app/contract_proof.py")
contract_proof = importlib.util.module_from_spec(spec)
spec.loader.exec_module(contract_proof)

SOURCE = """#include <stddef.h>
#ifdef PORK_RT_PROOF
#define LOOP(...) __VA_ARGS__
#else
#define LOOP(...)
#endif
void fill(unsigned char *d, size_t n) {
  for (size_t k = 0; k < n; ++k)
    LOOP(__CPROVER_assigns(k, __CPROVER_object_upto(d, n))
         __CPROVER_loop_invariant(k <= n && (pork_j < k ==> d[pork_j] == 7))
         __CPROVER_decreases(n - k))
    {
      d[k] = 7;
    }
}
"""

PROOF = """#include <stddef.h>
size_t pork_j;
void fill(unsigned char *d, size_t n)
  __CPROVER_requires(__CPROVER_is_fresh(d, n))
  __CPROVER_assigns(__CPROVER_object_upto(d, n))
  __CPROVER_ensures(pork_j < n ==> d[pork_j] == 7);
#include "fill.c"
void pork_proof_fill(void) {
  unsigned char *d;
  size_t n;
  HARNESS_CALL
}
int main(void) {
  PORK_PROOF();
  return 0;
}
"""

MUTANTS = [{"from": "d[k] = 7;", "to": "d[k] = 6;"}, {"from": "k < n; ++k", "to": "k + 1 < n; ++k"}]


def attempt(tmp, case, source=SOURCE, proof=PROOF, call="fill(d, n);", mutants=MUTANTS, relative=False):
    directory = Path(tmp) / case
    directory.mkdir()
    (directory / "fill.c").write_text(source)
    (directory / "proof.c").write_text(proof.replace("HARNESS_CALL", call))
    if relative:  # every path relative to the caller's directory
        os.chdir(tmp)
        directory = Path(case)
    try:
        contract_proof.prove(directory / "work", directory / "proof.c", directory / "fill.c", "fill", mutants,
                             timeout=120)
    except contract_proof.ProofError as error:
        return str(error)
    return None


def refused(tmp, case, words, **kw):
    error = attempt(tmp, case, **kw)
    assert error is not None and words in error, f"{case}: {error}"


with tempfile.TemporaryDirectory() as tmp:
    assert attempt(tmp, "holds") is None
    # Paths relative to the caller: the chain runs in another directory.
    here = os.getcwd()
    try:
        assert attempt(tmp, "relative", relative=True) is None
    finally:
        os.chdir(here)
    # A harness that does not call the function proves nothing.
    refused(tmp, "empty", "does not call fill", call="(void)d; (void)n;")
    # No main calling the harness.
    refused(tmp, "no_main", "has no main", proof=PROOF[:PROOF.index("int main")])
    # The loop contract hidden from the chain: the loop has none.
    refused(tmp, "no_macro", "has no loop contract", source=SOURCE.replace("PORK_RT_PROOF", "SOMETHING_ELSE"))
    # Quantifiers: write them with an arbitrary index.
    refused(tmp, "forall", "uses __CPROVER_forall",
            proof=PROOF.replace("__CPROVER_ensures(pork_j < n ==> d[pork_j] == 7)",
                                "__CPROVER_ensures(__CPROVER_forall { size_t i; (0 <= i && i < n) ==> d[i] == 7 })"))
    # A mutant the proof does not catch: without the ensures, stopping one
    # byte short keeps every loop invariant.
    refused(tmp, "weak", "mutant 0 of fill", mutants=[MUTANTS[1]],
            proof=PROOF.replace("  __CPROVER_ensures(pork_j < n ==> d[pork_j] == 7);", ";"))
    # A mutant that changes nothing, or whose text is not in the body.
    refused(tmp, "same", "changes nothing", mutants=[{"from": "d[k] = 7;", "to": "d[k] = 7;"}])
    refused(tmp, "absent", "does not occur exactly once", mutants=[{"from": "d[k] = 8;", "to": "d[k] = 6;"}])
    refused(tmp, "none", "no mutants", mutants=[])
    # The body itself wrong: the proof fails.
    refused(tmp, "wrong", "proof of fill failed", source=SOURCE.replace("d[k] = 7;", "d[k] = 8;"))
