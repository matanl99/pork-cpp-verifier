# Pork analysis flow

How pork goes from source to a verdict. Each function goes through the levels in order; one
that falls at a level is reported there. In Silver, each answer comes from the first step
that gives one. GitHub draws the diagram from the text below.

```mermaid
%%{init: {"flowchart": {"wrappingWidth": 320}}}%%
flowchart TD
  inputs["C++ source and compiler flags<br/>compilation database (-p) or flags after --"]
  clang["Clang<br/>typed AST and control-flow graph"]
  facts["Collect function facts<br/>local checks, loan analysis, call targets<br/>flow graphs; C translation for Silver"]
  trust[/"Contracts of std and trusted code<br/>(trust files)"/]
  stone["<b>Stone</b><br/>allowlist, loan model, visible effects<br/>across the call graph"]
  bronze["<b>Bronze</b><br/>declared PORK_DEPENDS against the inferred flow<br/>--flow shows the inferred flow"]

  subgraph silver ["Silver (--silver)"]
    models["C models and proof harnesses<br/>preconditions, postconditions, invariants, size bounds"]
    cache["Cache<br/>a saved answer for the same program is reused"]
    fuzz["Random runs (cc)<br/>reachability check: can only show<br/>that statements are reached"]
    hunt["Search pass (CBMC)<br/>a few loop iterations;<br/>an error found is a real run"]
    eva["Frama-C/Eva<br/>abstract interpretation; can only prove"]
    prove["CBMC or ESBMC<br/>proof of the generated C"]
  end

  report["<b>Report</b><br/>verdict per function with reason and help entry<br/>summary; functions without an answer (stderr)<br/>every finding: --silver-findings=all<br/>JSON: --reasons-out, --verdicts-out"]

  inputs --> clang --> facts --> stone
  trust -.-> stone
  stone -->|Stone| bronze
  stone -->|not Stone, or trusted| report
  bronze -->|Silver requested,<br/>requirements hold| models
  bronze -->|Stone / Bronze, or a<br/>requirement broken| report
  models -->|no translation yet| report
  models --> cache
  cache -->|saved answer| report
  cache -->|reachability program| fuzz
  cache -->|proof program| hunt
  fuzz -->|all reached| report
  fuzz -->|statements not reached| prove
  hunt -->|finding| report
  hunt -->|nothing found| eva
  eva -->|proved| report
  eva -->|not proved| prove
  prove -->|proof, finding or no answer| report

  classDef level fill:#e6edf3,stroke:#60758a
  classDef out fill:#e0efe9,stroke:#60758a
  class stone,bronze level
  class report out
```
