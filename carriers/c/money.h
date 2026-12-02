/*
 * @pwngh/money
 *
 * Copyright (c) Preston Neal
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE.md file in the root directory of this source tree.
 *
 * The C carrier: the money semantics in C99, pinned by the conformance vectors
 * (prove.c runs them) and nothing else. One source file and this header, no
 * dependencies beyond the C standard headers. C99 has no 128-bit integer, so the
 * intermediates the vectors push past 64 bits are built from two 64-bit halves.
 *
 * Every amount is an int64_t of minor units. Calls that can fail return a
 * money_status and write their result through the last pointer only on
 * MONEY_OK: MONEY_OVERFLOW where the TypeScript throws RangeError (a result
 * outside i64), MONEY_INVALID where it throws TypeError (a broken premise). The
 * untrusted boundaries (money_parse, money_decode, money_decode_scaled) return 1
 * or 0, the TypeScript's value or null.
 */

#ifndef PWNGH_MONEY_H
#define PWNGH_MONEY_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
  MONEY_OK = 0,
  MONEY_OVERFLOW = 1,
  MONEY_INVALID = 2
} money_status;

/* halfEven ties to the even quotient; halfUp ties away from zero. */
typedef enum {
  MONEY_FLOOR,
  MONEY_CEIL,
  MONEY_TRUNC,
  MONEY_HALF_EVEN,
  MONEY_HALF_UP
} money_rounding;

/* A signed 128-bit integer in two's complement, high half first. */
typedef struct {
  uint64_t hi;
  uint64_t lo;
} money_i128;

/* Longest currency code, and buffer sizes that always fit the wire forms. */
#define MONEY_CURRENCY_MAX 12
#define MONEY_WIRE_MAX 40
#define MONEY_SCALED_WIRE_MAX 44
#define MONEY_MAX_SCALE 18

/* ISO 4217 minor-unit exponent; 2 for any unlisted code. */
int money_exponent(const char *currency);

money_status money_add(int64_t a, int64_t b, int64_t *out);
money_status money_mul(int64_t a, int64_t k, int64_t *out);

/* num / den rounded by mode. A zero divisor is MONEY_INVALID. */
money_status money_div_round(int64_t num, int64_t den, money_rounding mode,
                             int64_t *out);

/* value * num / den through a 128-bit intermediate, rounded once. */
money_status money_mul_div(int64_t value, int64_t num, int64_t den,
                           money_rounding mode, int64_t *out);

/*
 * Converts minor units of `from` to `to` at the rate num / den, with the
 * 10^(exp(to) - exp(from)) rescale in the same division. A non-positive den or
 * negative num is MONEY_INVALID.
 */
money_status money_convert(const char *from, int64_t minor, const char *to,
                           int64_t num, int64_t den, money_rounding mode,
                           int64_t *out);

/* Splits minor across weights with no lost unit (largest remainders, ties to
 * the lower index). shares has room for n values and must not overlap
 * weights. */
money_status money_allocate(int64_t minor, const int64_t *weights, size_t n,
                            int64_t *shares);

/* Floors each basis-point share toward zero and returns the rest. */
money_status money_split_bps(int64_t minor, const int *bps, size_t n,
                             int64_t *shares, int64_t *remainder);

/* Left fold, checked at every step: an intermediate overflow is
 * MONEY_OVERFLOW even when the final sum would fit. */
money_status money_fold(const int64_t *values, size_t n, int64_t *out);

/*
 * Parses a decimal string to minor units at exponent exp: optional minus,
 * digits plain or comma-grouped, at most exp fraction digits. Returns 0 for
 * every rejection.
 */
int money_parse(const char *text, int exp, int64_t *out);

/*
 * Formats minor units with 3-digit grouping; exp is nonnegative, and group
 * and decimal are inserted as given. Writes at
 * most cap bytes including the terminator and returns the length the full
 * text needs, like snprintf.
 */
size_t money_format(char *out, size_t cap, int64_t minor, int exp,
                    const char *group, const char *decimal);

/* Canonical wire form CUR:minor. A bad currency or cap below
 * MONEY_WIRE_MAX is MONEY_INVALID. */
money_status money_encode(char *out, size_t cap, const char *currency,
                          int64_t minor);

/* Strict wire decode; currency needs MONEY_CURRENCY_MAX + 1 bytes. */
int money_decode(const char *text, char *currency, int64_t *minor);

/* quantity units at price minor units per `per` units, rounded once. per must
 * be positive. */
money_status money_meter(int64_t quantity, int64_t price, int64_t per,
                         money_rounding mode, int64_t *out);

/* A metered total: the exact sum of quantity * price at a fixed per. */
typedef struct {
  int64_t per;
  money_i128 sum;
} money_meter_total;

money_status money_meter_start(money_meter_total *total, int64_t per);

/* Adds a line; MONEY_OVERFLOW once sum / per leaves i64 range, leaving the
 * total unchanged. */
money_status money_meter_add(money_meter_total *total, int64_t quantity,
                             int64_t price);

money_status money_meter_read(const money_meter_total *total,
                              money_rounding mode, int64_t *out);

/* Scaled amounts: units of 10^-scale of a whole unit, scale from the
 * currency's exponent to MONEY_MAX_SCALE. */
money_status money_to_scaled(const char *currency, int64_t minor, int scale,
                             int64_t *units);
money_status money_from_scaled(const char *currency, int scale, int64_t units,
                               money_rounding mode, int64_t *minor);

/* Canonical scaled wire form CUR:unitse-scale. */
money_status money_encode_scaled(char *out, size_t cap, const char *currency,
                                 int scale, int64_t units);
int money_decode_scaled(const char *text, char *currency, int *scale,
                        int64_t *units);

#endif
