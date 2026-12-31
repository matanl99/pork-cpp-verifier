# HLP-TIMEOUT-5: possible cost of modelling text or sequence growth

**When you see it:**

- `not silver: prover failed: …; possible model cost from …`

**Why:** The safety proof ran out of time. The locations point to work in
the model. They cannot establish what took most of the time.

- For a local string stream covered by SLV-176, the proof follows the
  characters, positions and flags. Splitting one chain of insertions into
  separate statements still models the writes. A stream whose contents
  Silver leaves unknown under SLV-155 does not trigger this stream hint.
- Concatenation and appending a string can copy characters up to the
  model bound. Increasing the available space can add work.
- A loop that appends elements has to account for the changing size and
  the elements written. Extracting a helper that only finds the next
  token leaves the loop that stores the tokens in the proof.

**What to try.** Prove the named function alone with
`--silver-function=NAME`. Check whether the input sizes really need the
current bound. A smaller model covers fewer inputs. Use a precondition
only when the callers meet it. A helper with a contract can reduce the
work in its callers, but Silver must still check the helper itself.

**When to stop.** If the same writes remain and the proof still times out,
there may be no practical way to prove this function at the required sizes
today. Record the missing proof and the bounds tried. Repeatedly splitting
the function or weakening its contract does not establish safety.

See [general timeout advice](HLP-TIMEOUT-1.md) and
[input-dependent loops](HLP-TIMEOUT-2.md). Rules SLV-35, SLV-155, SLV-176
and SLV-192.
