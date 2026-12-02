# Scaled amounts

A minor unit is the smallest amount a currency settles in, but not always the
smallest amount you need to record. A 1,234-token call at 80 cents per million
tokens costs $0.0009872. A scaled amount stores that exactly.

## The shape

A `ScaledAmount` is `{ currency, scale, units }`. `units` counts 10^-scale of a
whole unit: dollars to 9 places is scale 9, and one unit is a billionth of a
dollar. `scale` runs from the currency's exponent up to `MAX_SCALE` (18), and
`units` is a signed 64-bit integer, like `minor`.

```ts
import { scaled, meter } from '@pwngh/money';

// 80 cents per million tokens is 800,000,000 billionths of a dollar per million.
const cost = scaled(
  'USD',
  9,
  meter(1_234n, 800_000_000n, 1_000_000n, 'halfEven'),
);
// { currency: 'USD', scale: 9, units: 987200n }, $0.0009872
```

The scale is part of the value: the same quantity at scale 6 and at scale 9 is
two different amounts with two different wire strings.

## Converting

Into a scale is exact. Out of one is a named rounding, and there is no other way
back to minor units.

```ts
import { amount, fromScaled, toScaled } from '@pwngh/money';

toScaled(amount('USD', 1234n), 9); // units 12340000000n; throws past i64
fromScaled(cost, 'halfEven'); // amount('USD', 0n)
fromScaled(cost, 'ceil'); // amount('USD', 1n)
```

## The wire

`encodeScaled` writes `CUR:unitse-scale`, one string per value: `USD:987200e-9`.
`decodeScaled` is the untrusted boundary and returns `null` for anything that
is not canonical: leading zeros, `-0`, a scale below the currency's exponent or
above 18, or units outside i64. Decoding then encoding returns the same bytes.

```ts
import { decodeScaled, encodeScaled } from '@pwngh/money';

encodeScaled(cost); // 'USD:987200e-9'
decodeScaled('USD:987200e-9'); // { currency: 'USD', scale: 9, units: 987200n }
decodeScaled('USD:0987200e-9'); // null
```

The plain `decode` rejects scaled strings, and `decodeScaled` rejects plain
ones, so the two forms never mix.
