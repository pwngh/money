/*
 * @pwngh/money
 *
 * Copyright (c) Preston Neal
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE.md file in the root directory of this source tree.
 *
 * The C carrier's arithmetic. See money.h for the surface. The 128-bit helpers
 * at the top are the whole reason this file is longer than the TypeScript:
 * products of two i64 values, the sums of those products, and the quotients
 * that bring them back are done on two uint64_t halves, never __int128.
 */

#include "money.h"

#include <string.h>

#define SIGN_BIT ((uint64_t)1 << 63)

/* --- 128-bit integers ---------------------------------------------------- */

static money_i128 make(uint64_t hi, uint64_t lo) {
  money_i128 r;
  r.hi = hi;
  r.lo = lo;
  return r;
}

static money_i128 from_i64(int64_t v) {
  return make(v < 0 ? UINT64_MAX : 0, (uint64_t)v);
}

static int is_negative(money_i128 a) { return (a.hi & SIGN_BIT) != 0; }

static int is_zero(money_i128 a) { return a.hi == 0 && a.lo == 0; }

static money_i128 add(money_i128 a, money_i128 b) {
  uint64_t lo = a.lo + b.lo;
  return make(a.hi + b.hi + (lo < a.lo), lo);
}

static money_i128 negate(money_i128 a) {
  uint64_t lo = ~a.lo + 1;
  return make(~a.hi + (lo == 0), lo);
}

/* Signed comparison: flipping the sign bit orders the high halves unsigned. */
static int compare(money_i128 a, money_i128 b) {
  uint64_t ah = a.hi ^ SIGN_BIT;
  uint64_t bh = b.hi ^ SIGN_BIT;
  if (ah != bh) return ah < bh ? -1 : 1;
  if (a.lo != b.lo) return a.lo < b.lo ? -1 : 1;
  return 0;
}

/* Unsigned comparison and subtraction, for magnitudes. */
static int compare_unsigned(money_i128 a, money_i128 b) {
  if (a.hi != b.hi) return a.hi < b.hi ? -1 : 1;
  if (a.lo != b.lo) return a.lo < b.lo ? -1 : 1;
  return 0;
}

static money_i128 sub_unsigned(money_i128 a, money_i128 b) {
  return make(a.hi - b.hi - (a.lo < b.lo), a.lo - b.lo);
}

/* |a| as an unsigned 128-bit value; |-2^127| is 2^127, which still fits. */
static money_i128 magnitude(money_i128 a) {
  return is_negative(a) ? negate(a) : a;
}

static uint64_t magnitude64(int64_t v) {
  return v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
}

/* The full 128-bit product of two uint64_t, from 32-bit halves. */
static money_i128 mul_unsigned64(uint64_t a, uint64_t b) {
  uint64_t a0 = a & 0xffffffffu;
  uint64_t a1 = a >> 32;
  uint64_t b0 = b & 0xffffffffu;
  uint64_t b1 = b >> 32;
  uint64_t p00 = a0 * b0;
  uint64_t p01 = a0 * b1;
  uint64_t p10 = a1 * b0;
  uint64_t p11 = a1 * b1;
  uint64_t mid = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
  return make(p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32),
              (p00 & 0xffffffffu) | (mid << 32));
}

/* The exact product of two int64_t; it always fits in 128 bits. */
static money_i128 mul64(int64_t a, int64_t b) {
  money_i128 p = mul_unsigned64(magnitude64(a), magnitude64(b));
  return (a < 0) != (b < 0) ? negate(p) : p;
}

/* a * m for a signed a and small unsigned m; 0 when |a * m| reaches 2^127. */
static int mul_small(money_i128 a, uint64_t m, money_i128 *out) {
  money_i128 mag = magnitude(a);
  money_i128 lo = mul_unsigned64(mag.lo, m);
  money_i128 hi = mul_unsigned64(mag.hi, m);
  money_i128 p;
  if (hi.hi != 0) return 0;
  p = make(lo.hi + hi.lo, lo.lo);
  if (p.hi < lo.hi || (p.hi & SIGN_BIT) != 0) return 0;
  *out = is_negative(a) ? negate(p) : p;
  return 1;
}

/* Unsigned long division, one bit at a time. d is nonzero and at most 2^127. */
static void divmod_unsigned(money_i128 n, money_i128 d, money_i128 *q,
                            money_i128 *r) {
  money_i128 quotient = make(0, 0);
  money_i128 rest = make(0, 0);
  int i;
  for (i = 127; i >= 0; i -= 1) {
    uint64_t bit = i >= 64 ? (n.hi >> (i - 64)) & 1u : (n.lo >> i) & 1u;
    rest = make((rest.hi << 1) | (rest.lo >> 63), (rest.lo << 1) | bit);
    if (compare_unsigned(rest, d) >= 0) {
      rest = sub_unsigned(rest, d);
      if (i >= 64)
        quotient.hi |= (uint64_t)1 << (i - 64);
      else
        quotient.lo |= (uint64_t)1 << i;
    }
  }
  *q = quotient;
  *r = rest;
}

/* Signed division truncating toward zero; the remainder takes n's sign. */
static void divmod(money_i128 n, money_i128 d, money_i128 *q, money_i128 *r) {
  divmod_unsigned(magnitude(n), magnitude(d), q, r);
  if (is_negative(n) != is_negative(d)) *q = negate(*q);
  if (is_negative(n)) *r = negate(*r);
}

static int to_i64(money_i128 a, int64_t *out) {
  if (a.hi == 0 && a.lo < SIGN_BIT) {
    *out = (int64_t)a.lo;
    return 1;
  }
  if (a.hi == UINT64_MAX && a.lo >= SIGN_BIT) {
    uint64_t mag = ~a.lo + 1;
    *out = mag == SIGN_BIT ? INT64_MIN : -(int64_t)mag;
    return 1;
  }
  return 0;
}

static int64_t from_magnitude(uint64_t mag, int negative) {
  if (!negative) return (int64_t)mag;
  return mag == SIGN_BIT ? INT64_MIN : -(int64_t)mag;
}

static money_status narrow(money_i128 a, int64_t *out) {
  return to_i64(a, out) ? MONEY_OK : MONEY_OVERFLOW;
}

/* --- rounding ------------------------------------------------------------ */

/* divRound on 128-bit operands, mirroring src/money.ts step for step. */
static money_status div_round(money_i128 num, money_i128 den,
                              money_rounding mode, int64_t *out) {
  money_i128 q;
  money_i128 r;
  money_i128 step;
  int negative;
  if (is_zero(den)) return MONEY_INVALID;
  divmod(num, den, &q, &r);
  if (is_zero(r)) return narrow(q, out);
  negative = is_negative(num) != is_negative(den);
  step = negative ? from_i64(-1) : from_i64(1);
  switch (mode) {
    case MONEY_TRUNC:
      return narrow(q, out);
    case MONEY_FLOOR:
      return narrow(negative ? add(q, step) : q, out);
    case MONEY_CEIL:
      return narrow(negative ? q : add(q, step), out);
    case MONEY_HALF_EVEN:
    case MONEY_HALF_UP: {
      money_i128 rest = magnitude(r);
      money_i128 twice = make((rest.hi << 1) | (rest.lo >> 63), rest.lo << 1);
      int order = compare_unsigned(twice, magnitude(den));
      if (order < 0) return narrow(q, out);
      if (order > 0 || mode == MONEY_HALF_UP) return narrow(add(q, step), out);
      return narrow((q.lo & 1u) == 0 ? q : add(q, step), out);
    }
  }
  return MONEY_INVALID;
}

/* --- arithmetic ---------------------------------------------------------- */

static const struct {
  const char *code;
  int exp;
} EXPONENTS[] = {
    {"BIF", 0}, {"CLP", 0}, {"DJF", 0}, {"GNF", 0}, {"ISK", 0}, {"JPY", 0},
    {"KMF", 0}, {"KRW", 0}, {"PYG", 0}, {"RWF", 0}, {"UGX", 0}, {"UYI", 0},
    {"VND", 0}, {"VUV", 0}, {"XAF", 0}, {"XOF", 0}, {"XPF", 0}, {"BHD", 3},
    {"IQD", 3}, {"JOD", 3}, {"KWD", 3}, {"LYD", 3}, {"OMR", 3}, {"TND", 3},
    {"CLF", 4}, {"UYW", 4},
};

int money_exponent(const char *currency) {
  size_t i;
  for (i = 0; i < sizeof EXPONENTS / sizeof EXPONENTS[0]; i += 1) {
    if (strcmp(EXPONENTS[i].code, currency) == 0) return EXPONENTS[i].exp;
  }
  return 2;
}

money_status money_add(int64_t a, int64_t b, int64_t *out) {
  return narrow(add(from_i64(a), from_i64(b)), out);
}

money_status money_mul(int64_t a, int64_t k, int64_t *out) {
  return narrow(mul64(a, k), out);
}

money_status money_div_round(int64_t num, int64_t den, money_rounding mode,
                             int64_t *out) {
  return div_round(from_i64(num), from_i64(den), mode, out);
}

money_status money_mul_div(int64_t value, int64_t num, int64_t den,
                           money_rounding mode, int64_t *out) {
  return div_round(mul64(value, num), from_i64(den), mode, out);
}

static uint64_t power_of_ten(int k) {
  uint64_t p = 1;
  while (k-- > 0) p *= 10;
  return p;
}

/*
 * minor * num * 10^expTo / (den * 10^expFrom), with the common powers of ten
 * cancelled first so the numerator only grows when the quotient must too: a
 * numerator past 128 bits over a denominator below 2^63 cannot fit i64.
 */
money_status money_convert(const char *from, int64_t minor, const char *to,
                           int64_t num, int64_t den, money_rounding mode,
                           int64_t *out) {
  int shift;
  money_i128 n;
  money_i128 d;
  if (den <= 0 || num < 0) return MONEY_INVALID;
  shift = money_exponent(to) - money_exponent(from);
  n = mul64(minor, num);
  d = from_i64(den);
  if (shift >= 0) {
    if (!mul_small(n, power_of_ten(shift), &n)) return MONEY_OVERFLOW;
  } else if (!mul_small(d, power_of_ten(-shift), &d)) {
    return MONEY_OVERFLOW;
  }
  return div_round(n, d, mode, out);
}

money_status money_allocate(int64_t minor, const int64_t *weights, size_t n,
                            int64_t *shares) {
  money_i128 total = make(0, 0);
  int negative = minor < 0;
  uint64_t mag = magnitude64(minor);
  uint64_t used = 0;
  uint64_t remainder;
  size_t i;
  money_i128 prev_frac = make(0, 0);
  size_t prev = 0;
  int have_prev = 0;
  if (n == 0) return MONEY_INVALID;
  for (i = 0; i < n; i += 1) {
    if (weights[i] < 0) return MONEY_INVALID;
    total = add(total, from_i64(weights[i]));
  }
  if (is_zero(total)) return MONEY_INVALID;
  for (i = 0; i < n; i += 1) {
    money_i128 q;
    money_i128 r;
    divmod_unsigned(mul_unsigned64(mag, (uint64_t)weights[i]), total, &q, &r);
    shares[i] = from_magnitude(q.lo, negative);
    used += q.lo;
  }
  /* The leftover units go one each to the largest remainders, ties to the
   * lower index: walk that order without sorting, from each pick to the next
   * one below it. */
  for (remainder = mag - used; remainder > 0; remainder -= 1) {
    size_t best = n;
    money_i128 best_frac = make(0, 0);
    for (i = 0; i < n; i += 1) {
      money_i128 q;
      money_i128 frac;
      int order;
      divmod_unsigned(mul_unsigned64(mag, (uint64_t)weights[i]), total, &q,
                      &frac);
      if (have_prev) {
        order = compare_unsigned(frac, prev_frac);
        if (order > 0 || (order == 0 && i <= prev)) continue;
      }
      order = best == n ? 1 : compare_unsigned(frac, best_frac);
      if (order > 0) {
        best = i;
        best_frac = frac;
      }
    }
    shares[best] += negative ? -1 : 1;
    prev = best;
    prev_frac = best_frac;
    have_prev = 1;
  }
  return MONEY_OK;
}

money_status money_split_bps(int64_t minor, const int *bps, size_t n,
                             int64_t *shares, int64_t *remainder) {
  long total = 0;
  money_i128 used = make(0, 0);
  size_t i;
  for (i = 0; i < n; i += 1) {
    if (bps[i] < 0) return MONEY_INVALID;
    total += bps[i];
    if (total > 10000) return MONEY_INVALID;
  }
  for (i = 0; i < n; i += 1) {
    money_i128 q;
    money_i128 r;
    divmod(mul64(minor, bps[i]), from_i64(10000), &q, &r);
    to_i64(q, &shares[i]);
    used = add(used, q);
  }
  return narrow(add(from_i64(minor), negate(used)), remainder);
}

money_status money_fold(const int64_t *values, size_t n, int64_t *out) {
  int64_t sum = 0;
  size_t i;
  for (i = 0; i < n; i += 1) {
    if (narrow(add(from_i64(sum), from_i64(values[i])), &sum) != MONEY_OK)
      return MONEY_OVERFLOW;
  }
  *out = sum;
  return MONEY_OK;
}

/* --- metering ------------------------------------------------------------ */

money_status money_meter(int64_t quantity, int64_t price, int64_t per,
                         money_rounding mode, int64_t *out) {
  if (per <= 0) return MONEY_INVALID;
  return div_round(mul64(quantity, price), from_i64(per), mode, out);
}

money_status money_meter_start(money_meter_total *total, int64_t per) {
  if (per <= 0) return MONEY_INVALID;
  total->per = per;
  total->sum = make(0, 0);
  return MONEY_OK;
}

/* |sum| < 2^63 * per and |quantity * price| <= 2^126, so the sum never
 * leaves 128 bits before the range check. */
money_status money_meter_add(money_meter_total *total, int64_t quantity,
                             int64_t price) {
  money_i128 sum;
  if (total->per <= 0) return MONEY_INVALID;
  sum = add(total->sum, mul64(quantity, price));
  if (compare(sum, mul64(INT64_MIN, total->per)) < 0 ||
      compare(sum, mul64(INT64_MAX, total->per)) > 0)
    return MONEY_OVERFLOW;
  total->sum = sum;
  return MONEY_OK;
}

money_status money_meter_read(const money_meter_total *total,
                              money_rounding mode, int64_t *out) {
  return div_round(total->sum, from_i64(total->per), mode, out);
}

/* --- scaled amounts ------------------------------------------------------ */

static int scale_factor(const char *currency, int scale, int64_t *factor) {
  int exp = money_exponent(currency);
  if (scale < exp || scale > MONEY_MAX_SCALE) return 0;
  *factor = (int64_t)power_of_ten(scale - exp);
  return 1;
}

money_status money_to_scaled(const char *currency, int64_t minor, int scale,
                             int64_t *units) {
  int64_t factor;
  if (!scale_factor(currency, scale, &factor)) return MONEY_INVALID;
  return narrow(mul64(minor, factor), units);
}

money_status money_from_scaled(const char *currency, int scale, int64_t units,
                               money_rounding mode, int64_t *minor) {
  int64_t factor;
  if (!scale_factor(currency, scale, &factor)) return MONEY_INVALID;
  return div_round(from_i64(units), from_i64(factor), mode, minor);
}

/* --- text ---------------------------------------------------------------- */

static int is_digit(char c) { return c >= '0' && c <= '9'; }

/* Writes mag in decimal; buf needs 21 bytes. Returns the length. */
static size_t write_u64(char *buf, uint64_t mag) {
  char digits[20];
  size_t len = 0;
  size_t n = 0;
  do {
    digits[n++] = (char)('0' + mag % 10);
    mag /= 10;
  } while (mag != 0);
  while (n > 0) buf[len++] = digits[--n];
  buf[len] = '\0';
  return len;
}

/* Writes v in decimal; buf needs 21 bytes. Returns the length. */
static size_t write_i64(char *buf, int64_t v) {
  if (v >= 0) return write_u64(buf, (uint64_t)v);
  buf[0] = '-';
  return 1 + write_u64(buf + 1, magnitude64(v));
}

/* Adds one decimal digit to a magnitude, saturating past 2^63. */
static void push_digit(uint64_t *mag, char c) {
  uint64_t d = (uint64_t)(c - '0');
  if (*mag > SIGN_BIT) return;
  *mag = *mag > (SIGN_BIT - d) / 10 ? SIGN_BIT + 1 : *mag * 10 + d;
}

static int fits(uint64_t mag, int negative) {
  return negative ? mag <= SIGN_BIT : mag < SIGN_BIT;
}

/* [A-Z]{3,12}; returns the code's length or 0. */
static size_t currency_length(const char *text) {
  size_t n = 0;
  while (n <= MONEY_CURRENCY_MAX && text[n] >= 'A' && text[n] <= 'Z') n += 1;
  return n >= 3 && n <= MONEY_CURRENCY_MAX ? n : 0;
}

/* 0|-?[1-9][0-9]* within i64; returns the characters read or 0. */
static size_t read_canonical(const char *text, int64_t *out) {
  size_t i = 0;
  int negative = 0;
  uint64_t mag = 0;
  if (text[0] == '0') {
    *out = 0;
    return 1;
  }
  if (text[i] == '-') {
    negative = 1;
    i += 1;
  }
  if (text[i] < '1' || text[i] > '9') return 0;
  while (is_digit(text[i])) push_digit(&mag, text[i++]);
  if (!fits(mag, negative)) return 0;
  *out = from_magnitude(mag, negative);
  return i;
}

int money_parse(const char *text, int exp, int64_t *out) {
  const char *p = text;
  int negative = 0;
  uint64_t mag = 0;
  size_t run = 0;
  long fraction = 0;
  long k;
  if (*p == '-') {
    negative = 1;
    p += 1;
  }
  while (is_digit(p[run])) run += 1;
  if (run == 0) return 0;
  if (p[run] == ',') {
    if (run > 3) return 0;
    while (is_digit(*p)) push_digit(&mag, *p++);
    while (*p == ',') {
      p += 1;
      if (!is_digit(p[0]) || !is_digit(p[1]) || !is_digit(p[2]) ||
          is_digit(p[3]))
        return 0;
      for (k = 0; k < 3; k += 1) push_digit(&mag, *p++);
    }
  } else {
    while (is_digit(*p)) push_digit(&mag, *p++);
  }
  if (*p == '.') {
    p += 1;
    while (is_digit(p[fraction])) fraction += 1;
    if (fraction == 0 || exp == 0 || fraction > exp) return 0;
    while (is_digit(*p)) push_digit(&mag, *p++);
  }
  if (*p != '\0') return 0;
  for (k = fraction; k < exp; k += 1) push_digit(&mag, '0');
  if (!fits(mag, negative)) return 0;
  *out = from_magnitude(mag, negative);
  return 1;
}

/* Appends text to a bounded buffer, counting the full length either way. */
static void put(char *out, size_t cap, size_t *len, const char *text) {
  for (; *text != '\0'; text += 1) {
    if (*len + 1 < cap) out[*len] = *text;
    *len += 1;
  }
}

size_t money_format(char *out, size_t cap, int64_t minor, int exp,
                    const char *group, const char *decimal) {
  char digits[21];
  char one[2] = {0, 0};
  size_t len = 0;
  size_t count;
  size_t total;
  size_t whole;
  size_t k;
  if (exp < 0) exp = 0;
  count = write_u64(digits, magnitude64(minor));
  total = count > (size_t)exp ? count : (size_t)exp + 1;
  whole = total - (size_t)exp;
  if (minor < 0) put(out, cap, &len, "-");
  for (k = 0; k < total; k += 1) {
    if (k == whole) put(out, cap, &len, decimal);
    if (k > 0 && k < whole && (whole - k) % 3 == 0) put(out, cap, &len, group);
    one[0] = k < total - count ? '0' : digits[k - (total - count)];
    put(out, cap, &len, one);
  }
  if (cap > 0) out[len < cap ? len : cap - 1] = '\0';
  return len;
}

money_status money_encode(char *out, size_t cap, const char *currency,
                          int64_t minor) {
  size_t n = currency_length(currency);
  if (n == 0 || currency[n] != '\0' || cap < MONEY_WIRE_MAX)
    return MONEY_INVALID;
  memcpy(out, currency, n);
  out[n] = ':';
  write_i64(out + n + 1, minor);
  return MONEY_OK;
}

int money_decode(const char *text, char *currency, int64_t *minor) {
  size_t n = currency_length(text);
  size_t read;
  int64_t value;
  if (n == 0 || text[n] != ':') return 0;
  read = read_canonical(text + n + 1, &value);
  if (read == 0 || text[n + 1 + read] != '\0') return 0;
  memcpy(currency, text, n);
  currency[n] = '\0';
  *minor = value;
  return 1;
}

money_status money_encode_scaled(char *out, size_t cap, const char *currency,
                                 int scale, int64_t units) {
  size_t n = currency_length(currency);
  int64_t factor;
  size_t len;
  if (n == 0 || currency[n] != '\0' || cap < MONEY_SCALED_WIRE_MAX)
    return MONEY_INVALID;
  if (!scale_factor(currency, scale, &factor)) return MONEY_INVALID;
  memcpy(out, currency, n);
  out[n] = ':';
  len = n + 1 + write_i64(out + n + 1, units);
  out[len++] = 'e';
  out[len++] = '-';
  write_i64(out + len, scale);
  return MONEY_OK;
}

int money_decode_scaled(const char *text, char *currency, int *scale,
                        int64_t *units) {
  size_t n = currency_length(text);
  size_t read;
  const char *p;
  char code[MONEY_CURRENCY_MAX + 1];
  int64_t value;
  int places;
  int64_t factor;
  if (n == 0 || text[n] != ':') return 0;
  read = read_canonical(text + n + 1, &value);
  if (read == 0) return 0;
  p = text + n + 1 + read;
  if (p[0] != 'e' || p[1] != '-') return 0;
  p += 2;
  if (p[0] == '0' && p[1] == '\0') {
    places = 0;
  } else if (p[0] >= '1' && p[0] <= '9' && p[1] == '\0') {
    places = p[0] - '0';
  } else if (p[0] >= '1' && p[0] <= '9' && is_digit(p[1]) && p[2] == '\0') {
    places = (p[0] - '0') * 10 + (p[1] - '0');
  } else {
    return 0;
  }
  memcpy(code, text, n);
  code[n] = '\0';
  if (!scale_factor(code, places, &factor)) return 0;
  memcpy(currency, code, n + 1);
  *scale = places;
  *units = value;
  return 1;
}
