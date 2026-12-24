# Local ownership model (STN-244)

An allocation site identifies source text. A lifetime begins only on successful
completion of a new-expression. Give each such event a fresh identity, even if
the allocator reused the address. Track the sole responsible place separately
from the STN-62 loans that refer to that identity. Ordinary pointer assignment
cannot copy responsibility.

| Event | Required incoming state | Outgoing state |
|---|---|---|
| allocate and initialize | empty slot | owner of fresh i |
| constructor throws | no completed acquisition | unchanged after language cleanup |
| copy pointer or bind reference | live i | loan of i, owner unchanged |
| read through loan | same live i | unchanged |
| delete | original owner of live i, no later loan use | retired i, slot consumed |
| return, fallthrough or propagation | no untransferred live owner | exit |
| join | all reachable predecessors | union of alternatives |

Consumed differs from null. Deleting a consumed pointer is invalid. If even one
incoming alternative violates a requirement, reject. Preserve correlations by
checking alternatives separately or reject conservatively. Never drop an
obligation at a join. A return has no edge to the next statement.

## Traces

* Two iterations at site S create i1, release i1, create i2, release i2.
  A saved loan of i1 never permits reading i2. A finite implementation may
  require all owners and loans from S dead on every back edge. Reject loops
  until that condition can be checked.
* One arm releases i, the other keeps i. At the join a return leaks on the
  second arm and another delete repeats release on the first. Releasing and
  returning inside the first arm permits the second arm to clean up separately.
* Allocation failure or a throwing constructor before acquisition leaves no
  local obligation for that new-expression. Earlier live owners still need
  cleanup. A throw after acquisition needs a handler or automatic cleanup.
  Reject unmodelled exceptional edges.

## Boundaries

Keep STN-106 field recognition separate. Do not mark arbitrary expressions as
sanctioned field operations. Retain STN-185 and normal call checks. Initially
exclude calls, escapes, owner overwrites, pointer arithmetic, control transfers
outside the structured subset and forms without an exact lifetime identity.
No unknown operation may silently preserve a live owner. The first implementation
can use one fresh slot per function because it excludes loops and recursion.

Stone establishes lifetime discipline. Bronze still checks dependencies.
Do not let Silver or Gold treat unmodelled storage as a proved value.
See [executable traces](../examples/ownership/README.md).

## Analysis boundary

The translation unit's LoanContext caches immutable OwnershipFacts for
each function. LocalOwner checks syntax and identifies the original owner
and its allocation and release expressions. It never grants permission to
other functions. LoanChecker gives the scalar the place owner[*] and binds
pointer copies and references through its ordinary origin and loan tables.
The owner declaration is a sufficient identity within a single
iteration when every loan is confined to the body. A missing origin blocks acceptance.

The control-flow state carries a possible live obligation and a release
witness. At a join both can be present. Check the return before leaving its
block and check fallthrough at the exit. A released path rules out another
delete or a later use of a loan. Keep both arms even for constant conditions.

## Composed array storage

The owner buffer case combines a move-only array resource with an outer
copyable buffer. Assignment constructs the replacement before changing
the target. A loan into the old array must end before replacement.
The checks follow the fields and calls independently of class names.
Stone establishes lifetime and ownership. Silver uses a bounded array
and needs an index contract. Arbitrary allocator policies, uninitialized
storage and unrestricted pointer arithmetic remain outside this model.
