# Metering

Usage prices are often smaller than a cent. A model that charges 80 cents per
million tokens charges 0.09872 cents for a 1,234-token call. `meter` and the
metered total price that usage in whole integers, with one rounding.

## One line

`meter(quantity, price, per, mode)` is `quantity` units at `price` minor units
per `per` units, rounded once by `mode`.

```ts
import { meter } from '@pwngh/money';

meter(1_234n, 80n, 1_000_000n, 'halfEven'); // 0n: 0.09872 cents rounds to 0
meter(1_234n, 80n, 1_000_000n, 'ceil'); // 1n
meter(-1_234_567n, 80n, 1_000_000n, 'halfEven'); // -99n: a refund
```

Quantity, price and per are signed 64-bit integers. A refund is a negative
quantity. `per` must be positive. The product runs to 128 bits, and only the
rounded result is checked into i64.

## Many lines: round once

Rounding every call loses money, or overcharges. A thousand of those calls cost
98.72 cents. Rounded per call they cost 0 cents with `halfEven`, or $10.00 with
`ceil`. A metered total keeps the exact sum and rounds only when you read it.

```ts
import { meterAdd, meterRead, meterTotal } from '@pwngh/money';

let total = meterTotal(1_000_000n); // per million tokens
for (let call = 0; call < 1_000; call += 1) {
  total = meterAdd(total, 1_234n, 80n); // tokens, price per million
}
meterRead(total, 'halfEven'); // 99n
```

`per` is fixed when the total starts; each line brings its own quantity and
price. The total is a plain `{ per, sum }`, where `sum` is the exact sum of
quantity × price, so it can be stored and read later. `meterAdd` and
`meterRead` trust that object: store it unchanged, or rebuild it with
`meterTotal` and `meterAdd`.

## Overflow

The total is checked at every line, like [the fold](fold.md): once its exact
value (`sum / per`) leaves i64 range, `meterAdd` throws `RangeError`, even when
a later line would bring it back. Order matters. The sum never needs more than
128 bits.

## Fractional prices

`per` carries the extra decimals. $0.075 per million tokens is 7.5 cents per
million, so write it as `75n` per `10_000_000n`. To store or show a single
call's exact cost, see [Scaled amounts](scaled.md).
