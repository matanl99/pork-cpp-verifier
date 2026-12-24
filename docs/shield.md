# Delivery coverage

Shield starts with an independent inventory of one identified artifact.
The producer must account for all included code, including inline and
link-time contributions. It must leave the inventory incomplete whenever
it cannot establish that boundary. A list of analyzed files alone cannot
establish completeness.

Each entry identifies the contributing object, its build inputs and
settings, and the function USR. Object identities must distinguish
different contributions even if they have identical file names. Assign
one role per entry. A reference linked into the product has the product
role even if a specification also uses it. List external dependencies
and specification-only references separately so both remain visible.

Coverage requires exactly one matching observation per product entry.
The same USR in another object or build does not count. An empty product,
an unknown role, or an ambiguous inventory prevents coverage. Extra
observations outside the product have no effect.

This internal check assumes the inventory producer has validated its
inputs. It cannot certify a build or issue a command-line verdict alone.

## Deriving a level

An assessment consumes final function verdicts. A missing observation
prevents coverage. A trusted or rejected function inside a fully observed
product prevents a level. The assessment retains the affected functions.

For Stone functions, only an explicit successful flow check raises the
level to Bronze. A failed flow requirement leaves Stone. Silver retains
its existing proof requirements. Gold additionally requires a proved
witness. A missing, inconclusive or nonrestricting witness leaves Silver.

The product receives the lowest supported level. All functions at that
level are listed. Preconditions, assumptions and input bounds remain
attached to each function, including functions above the minimum.
Complete coverage can coexist with a proof limited to eight elements.
