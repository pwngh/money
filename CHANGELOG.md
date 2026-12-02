# Changelog

## 0.4.0 - 2026-12-02

### Added

- `families` maps each vector family to a version, in the main entry and `./fold`; `npm run emit` writes `money.families.json` and `fold.families.json`.
- A carrier declares the families it implements: an undeclared family is reported as unsupported and not run, and a declared family at another version fails.
- `DB_FAMILIES` declares the database carrier's families, and `unsupported(vectors)` returns the other families with their vector counts.
- `provePostgres` and `proveMysql` take an optional `families` and fail on a version mismatch before querying the engine.
- `meter(quantity, price, per, mode)` prices `quantity` units at `price` minor units per `per` units, rounded once.
- `meterTotal(per)`, `meterAdd` and `meterRead` keep an exact metered total and round only when read; `meterAdd` throws once the total leaves i64 range.
- The `meter` and `metersum` vector families cover refunds, all five rounding modes, 128-bit products and overflow traps.
- `ScaledAmount` holds an amount to `scale` decimal places, from the currency's exponent up to `MAX_SCALE` (18).
- `toScaled` converts an amount to a scale exactly; `fromScaled` converts back only through a named rounding mode.
- `encodeScaled` and `decodeScaled` are the canonical wire form, `USD:987200e-9`; `decodeScaled` returns `null` for non-canonical text.
- The `toscaled`, `fromscaled`, `scaledenc` and `scaleddec` vector families cover both directions and the wire form.
- A C carrier in `carriers/c/`: `money.c` and `money.h` in C99 with 128-bit intermediates from two 64-bit halves, passing every vector family; `make prove-c` runs it under GCC and Clang with AddressSanitizer and UBSan, in CI.

### Changed

- The C# runner reads `money.families.json` beside the vectors and reports undeclared families instead of failing on them.
- `money.prove()` in Postgres names each unsupported family in a notice.

### Fixed

- `format` inserts the group separator exactly as given; a `$` in it used to be read as a replacement pattern, so `$$` printed as `$`.
