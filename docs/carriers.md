# Carriers

A carrier is any second implementation of these semantics — a vendored copy,
C#, SQL, UdonSharp. Carriers never consume the TypeScript; they consume the
conformance vectors, and a carrier is done when every family it declares passes,
not before.

```bash
npm run emit -- out/
# money.vectors.json  fold.vectors.json  money.families.json  fold.families.json
# fold.wasm  money.sql  money.mysql.sql
```

The vectors are JSON-safe (bigints carried as strings) and byte-identical to the
constants embedded in the source — pinned by this repo's suite, so a projection
can never drift from the code that made it.

## Families

The first slot of a vector names its family: `div`, `muldiv`, `fold`, and so on.
`money.families.json` and `fold.families.json` map each family to a version, the
same maps the source exports as `families`. A carrier declares the families it
implements and the version of each, then runs the vectors by three rules:

- A family it does not declare is reported as unsupported, with its vector
  count. It is not run, and it is not a failure.
- A declared family at a different version is a failure.
- A declared family missing from the map is a failure.

So a new family never breaks a carrier that predates it; the carrier reports it
until someone implements it. A family's version rises only when its tuple shape
or meaning changes. New cases in the same shape keep the version, and a carrier
that fails them has a bug.

## What the vectors force

Every semantic that host languages disagree on is a named vector:

- **Negative quotients and ties**, per mode, across all four sign combinations
  (`±7/±2` under `floor`/`ceil`/`trunc`/`halfEven`/`halfUp`).
- **128-bit intermediates**: `muldiv` vectors sit near `I64_MAX · 10⁴`, so a
  carrier on native 64-bit integers must widen or fail the suite (C# uses
  `Int128`; SQL uses `numeric`/`DECIMAL`; C builds it from two 64-bit halves).
  `meter` and `metersum` vectors multiply two full i64 values.
- **Order-sensitive folding**: `[MAX, 1, −2]` must trap while `[−2, 1, MAX]`
  succeeds — the fold checks every step. `metersum` vectors pin the same rule
  for metered totals, with 128-bit sums.
- **Truncation toward zero** in splits, including negative-split behavior.
- **One canonical wire string per value** — re-encode must equal input, for
  plain amounts (`USD:1234`) and scaled ones (`USD:987200e-9`).

## Existing carriers

- **SQL** — Postgres and MySQL dialects ship in `@pwngh/money/db`; see
  [The database carrier](database.md). Declares `div`, `muldiv` and `bps`
  (`DB_FAMILIES`).
- **C#** — `carriers/csharp/` in this repo: a console runner over
  `money.vectors.json`, declaring all twelve families of 0.3.0, exit code =
  failure count. The arithmetic is a documented `Pwngh.Money` surface in
  `Runtime/Money.cs`; the runner only dispatches. `make prove-csharp`.
- **C** — `carriers/c/` in this repo: `money.c` and `money.h`, C99 with no
  dependencies and no `__int128`. `prove.c` runs `money.vectors.json` and
  `fold.vectors.json` and declares every family. `make prove-c` builds it under
  GCC and Clang with `-std=c99 -pedantic -Wall -Wextra -Werror` and runs it
  under AddressSanitizer and UBSan; `PROVE_C_CC` picks the compilers, and CI
  runs it on every push. An operand that does not fit `int64_t` counts as a
  throw, since the C surface cannot take it.
- **WASM hosts** — .NET and Unity load the emitted `fold.wasm` via wasmtime;
  loaders that allow nothing (Udon) reimplement the fold against
  `fold.vectors.json`.
- **Udon** — `carriers/udonsharp/` in this repo: the `com.pwngh.money` UPM
  package, a plain-C# `MoneyFold` pinned to the fold vectors, for the host that
  loads no WASM. Declares `fold`.

The C surface returns a status and writes its result through a pointer:

```c
#include "money.h"

int64_t cost;
if (money_meter(1234, 80, 1000000, MONEY_HALF_EVEN, &cost) != MONEY_OK) {
  /* MONEY_OVERFLOW past i64, MONEY_INVALID for a non-positive per */
}
```

A new carrier follows the same recipe: pick the families, implement them, run
the set, ship when no declared family fails.
