/*
 * @pwngh/money
 *
 * Copyright (c) Preston Neal
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE.md file in the root directory of this source tree.
 *
 * The C vector runner: reads money.vectors.json, fold.vectors.json and their
 * family maps from the directory `npm run emit` wrote (default out/), runs
 * every vector of a declared family against money.c, and exits with the
 * failure count. Families it does not declare are reported as unsupported and
 * not run. An operand that does not fit int64_t counts as a throw: the C
 * surface cannot be called with it.
 */

#include "money.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The families this carrier implements, by version (*.families.json). */
static const struct {
  const char *family;
  int version;
} DECLARED[] = {
    {"exp", 1},       {"parse", 1},      {"format", 1},    {"add", 1},
    {"mul", 1},       {"div", 1},        {"muldiv", 1},    {"conv", 1},
    {"enc", 1},       {"dec", 1},        {"alloc", 1},     {"bps", 1},
    {"meter", 1},     {"metersum", 1},   {"toscaled", 1},  {"fromscaled", 1},
    {"scaledenc", 1}, {"scaleddec", 1},  {"fold", 1},
};

#define DECLARED_COUNT (sizeof DECLARED / sizeof DECLARED[0])

/* --- a JSON reader, just enough for the emitted files -------------------- */

typedef enum { J_NULL, J_NUMBER, J_STRING, J_ARRAY, J_OBJECT } json_kind;

typedef struct json {
  json_kind kind;
  char *text;          /* string value, or object key list in `keys` */
  long number;
  struct json *items;  /* array items or object values */
  char **keys;         /* object keys */
  size_t len;
} json;

static const char *cursor;
static int json_error;

static void skip_space(void) {
  while (*cursor == ' ' || *cursor == '\n' || *cursor == '\r' ||
         *cursor == '\t')
    cursor += 1;
}

static char *read_string(void) {
  const char *start;
  char *out;
  size_t len = 0;
  if (*cursor != '"') {
    json_error = 1;
    return NULL;
  }
  start = ++cursor;
  while (*cursor != '"' && *cursor != '\0') {
    if (*cursor == '\\') {
      /* The emitted vectors carry no escapes; refuse rather than guess. */
      json_error = 1;
      return NULL;
    }
    cursor += 1;
  }
  if (*cursor != '"') {
    json_error = 1;
    return NULL;
  }
  len = (size_t)(cursor - start);
  cursor += 1;
  out = malloc(len + 1);
  if (out == NULL) {
    json_error = 1;
    return NULL;
  }
  memcpy(out, start, len);
  out[len] = '\0';
  return out;
}

static void read_value(json *out);

static void push(json *parent, json *child, char *key) {
  json *items = realloc(parent->items, (parent->len + 1) * sizeof *items);
  if (items == NULL) {
    json_error = 1;
    free(key);
    return;
  }
  parent->items = items;
  parent->items[parent->len] = *child;
  if (parent->kind == J_OBJECT) {
    char **keys = realloc(parent->keys, (parent->len + 1) * sizeof *keys);
    if (keys == NULL) {
      json_error = 1;
      free(key);
      return;
    }
    parent->keys = keys;
    parent->keys[parent->len] = key;
  }
  parent->len += 1;
}

static void read_value(json *out) {
  memset(out, 0, sizeof *out);
  skip_space();
  if (*cursor == '"') {
    out->kind = J_STRING;
    out->text = read_string();
  } else if (*cursor == '[' || *cursor == '{') {
    char close = *cursor == '[' ? ']' : '}';
    out->kind = *cursor == '[' ? J_ARRAY : J_OBJECT;
    cursor += 1;
    skip_space();
    if (*cursor == close) {
      cursor += 1;
      return;
    }
    while (!json_error) {
      json child;
      char *key = NULL;
      if (out->kind == J_OBJECT) {
        skip_space();
        key = read_string();
        skip_space();
        if (json_error || *cursor != ':') {
          json_error = 1;
          free(key);
          return;
        }
        cursor += 1;
      }
      read_value(&child);
      push(out, &child, key);
      skip_space();
      if (*cursor == ',') {
        cursor += 1;
      } else if (*cursor == close) {
        cursor += 1;
        return;
      } else {
        json_error = 1;
      }
    }
  } else if (strncmp(cursor, "null", 4) == 0) {
    out->kind = J_NULL;
    cursor += 4;
  } else if (*cursor == '-' || (*cursor >= '0' && *cursor <= '9')) {
    char *end;
    out->kind = J_NUMBER;
    errno = 0;
    out->number = strtol(cursor, &end, 10);
    if (errno != 0 || end == cursor) json_error = 1;
    cursor = end;
  } else {
    json_error = 1;
  }
}

static void json_free(json *v) {
  size_t i;
  for (i = 0; i < v->len; i += 1) {
    json_free(&v->items[i]);
    if (v->keys != NULL) free(v->keys[i]);
  }
  free(v->items);
  free(v->keys);
  free(v->text);
}

static int load(const char *path, json *out) {
  FILE *file = fopen(path, "rb");
  char *buffer;
  long size;
  if (file == NULL) return 0;
  fseek(file, 0, SEEK_END);
  size = ftell(file);
  fseek(file, 0, SEEK_SET);
  buffer = malloc((size_t)size + 1);
  if (buffer == NULL || fread(buffer, 1, (size_t)size, file) != (size_t)size) {
    free(buffer);
    fclose(file);
    return 0;
  }
  fclose(file);
  buffer[size] = '\0';
  cursor = buffer;
  json_error = 0;
  read_value(out);
  skip_space();
  if (*cursor != '\0') json_error = 1;
  free(buffer);
  if (json_error) {
    json_free(out);
    return 0;
  }
  return 1;
}

/* Writes a vector back as compact JSON, for failure lines. */
static void print_json(const json *v) {
  size_t i;
  switch (v->kind) {
    case J_NULL:
      fputs("null", stdout);
      break;
    case J_NUMBER:
      printf("%ld", v->number);
      break;
    case J_STRING:
      printf("\"%s\"", v->text);
      break;
    case J_ARRAY:
    case J_OBJECT:
      putchar(v->kind == J_ARRAY ? '[' : '{');
      for (i = 0; i < v->len; i += 1) {
        if (i > 0) putchar(',');
        if (v->kind == J_OBJECT) printf("\"%s\":", v->keys[i]);
        print_json(&v->items[i]);
      }
      putchar(v->kind == J_ARRAY ? ']' : '}');
      break;
  }
}

/* --- vector dispatch ----------------------------------------------------- */

static long failures;
static long ran;
static long ran_by_family[DECLARED_COUNT];

static void fail(const json *v, const char *got) {
  print_json(v);
  printf(" got %s\n", got);
  failures += 1;
}

static const char *S(const json *v, size_t i) {
  return i < v->len && v->items[i].kind == J_STRING ? v->items[i].text : "";
}

static int N(const json *v, size_t i) {
  return i < v->len ? (int)v->items[i].number : 0;
}

static int is_null(const json *v, size_t i) {
  return i < v->len && v->items[i].kind == J_NULL;
}

/* Strict decimal to int64_t; 0 when the text does not fit. */
static int I(const char *text, int64_t *out) {
  char *end;
  long long value;
  errno = 0;
  value = strtoll(text, &end, 10);
  if (errno != 0 || end == text || *end != '\0') return 0;
  *out = (int64_t)value;
  return 1;
}

static money_rounding mode_of(const char *name) {
  if (strcmp(name, "floor") == 0) return MONEY_FLOOR;
  if (strcmp(name, "ceil") == 0) return MONEY_CEIL;
  if (strcmp(name, "trunc") == 0) return MONEY_TRUNC;
  if (strcmp(name, "halfEven") == 0) return MONEY_HALF_EVEN;
  return MONEY_HALF_UP;
}

static void text_of(int64_t value, char *buf) {
  snprintf(buf, 32, "%lld", (long long)value);
}

/* Checks one numeric result against a decimal string or "throws". */
static void expect(const json *v, const char *want, money_status status,
                   int64_t got) {
  char buf[32];
  if (status != MONEY_OK) {
    if (strcmp(want, "throws") != 0) fail(v, "throw");
    return;
  }
  text_of(got, buf);
  if (strcmp(want, "throws") == 0)
    fail(v, "no throw");
  else if (strcmp(buf, want) != 0)
    fail(v, buf);
}

static void expect_text(const json *v, const char *want, money_status status,
                        const char *got) {
  if (status != MONEY_OK) {
    if (strcmp(want, "throws") != 0) fail(v, "throw");
  } else if (strcmp(want, "throws") == 0) {
    fail(v, "no throw");
  } else if (strcmp(got, want) != 0) {
    fail(v, got);
  }
}

/* Reads the int64_t operands at the given slots; an unfit one is a throw. */
static money_status operands(const json *v, const size_t *slots, size_t n,
                             int64_t *values) {
  size_t i;
  for (i = 0; i < n; i += 1) {
    if (!I(S(v, slots[i]), &values[i])) return MONEY_OVERFLOW;
  }
  return MONEY_OK;
}

static void run_alloc(const json *v) {
  const json *weights = &v->items[2];
  int64_t minor;
  int64_t *w = malloc((weights->len + 1) * sizeof *w);
  int64_t *shares = malloc((weights->len + 1) * sizeof *shares);
  money_status status = MONEY_OK;
  size_t i;
  if (!I(S(v, 1), &minor)) status = MONEY_OVERFLOW;
  for (i = 0; status == MONEY_OK && i < weights->len; i += 1) {
    if (!I(weights->items[i].text, &w[i])) status = MONEY_OVERFLOW;
  }
  if (status == MONEY_OK)
    status = money_allocate(minor, w, weights->len, shares);
  if (v->items[3].kind == J_STRING) {
    if (status == MONEY_OK) fail(v, "no throw");
  } else if (status != MONEY_OK) {
    fail(v, "throw");
  } else {
    const json *want = &v->items[3];
    int64_t total = 0;
    int ok = want->len == weights->len;
    for (i = 0; ok && i < want->len; i += 1) {
      char buf[32];
      text_of(shares[i], buf);
      if (strcmp(buf, want->items[i].text) != 0) ok = 0;
      if (money_add(total, shares[i], &total) != MONEY_OK) ok = 0;
    }
    if (!ok)
      fail(v, "different shares");
    else if (total != minor)
      fail(v, "does not conserve");
  }
  free(w);
  free(shares);
}

static void run_bps(const json *v) {
  const json *bps = &v->items[2];
  const json *want = &v->items[3];
  int *b = malloc((bps->len + 1) * sizeof *b);
  int64_t *shares = malloc((bps->len + 1) * sizeof *shares);
  int64_t minor;
  int64_t remainder;
  int64_t want_remainder;
  size_t i;
  int ok = I(S(v, 1), &minor) && I(S(v, 4), &want_remainder);
  for (i = 0; i < bps->len; i += 1) b[i] = (int)bps->items[i].number;
  if (!ok ||
      money_split_bps(minor, b, bps->len, shares, &remainder) != MONEY_OK) {
    fail(v, "throw");
  } else {
    int64_t total = remainder;
    ok = want->len == bps->len && remainder == want_remainder;
    for (i = 0; ok && i < bps->len; i += 1) {
      char buf[32];
      text_of(shares[i], buf);
      if (strcmp(buf, want->items[i].text) != 0) ok = 0;
      if (money_add(total, shares[i], &total) != MONEY_OK) ok = 0;
    }
    if (!ok)
      fail(v, "different shares");
    else if (total != minor)
      fail(v, "does not conserve");
  }
  free(b);
  free(shares);
}

static void run_metersum(const json *v) {
  const json *lines = &v->items[2];
  money_meter_total total;
  int64_t per;
  int64_t got = 0;
  money_status status = I(S(v, 1), &per) ? MONEY_OK : MONEY_OVERFLOW;
  size_t i;
  if (status == MONEY_OK) status = money_meter_start(&total, per);
  for (i = 0; status == MONEY_OK && i < lines->len; i += 1) {
    int64_t q;
    int64_t p;
    const json *line = &lines->items[i];
    if (!I(line->items[0].text, &q) || !I(line->items[1].text, &p))
      status = MONEY_OVERFLOW;
    else
      status = money_meter_add(&total, q, p);
  }
  if (status == MONEY_OK)
    status = money_meter_read(&total, mode_of(S(v, 3)), &got);
  expect(v, S(v, 4), status, got);
}

static void run_fold(const json *v) {
  const json *values = &v->items[1];
  int64_t *array = malloc((values->len + 1) * sizeof *array);
  int64_t got = 0;
  money_status status = MONEY_OK;
  size_t i;
  for (i = 0; status == MONEY_OK && i < values->len; i += 1) {
    if (!I(values->items[i].text, &array[i])) status = MONEY_OVERFLOW;
  }
  if (status == MONEY_OK) status = money_fold(array, values->len, &got);
  expect(v, S(v, 2), status, got);
  free(array);
}

static void run(const json *v) {
  const char *kind = S(v, 0);
  int64_t x[4] = {0, 0, 0, 0};
  int64_t got = 0;
  money_status status;
  char buf[MONEY_SCALED_WIRE_MAX];
  char currency[MONEY_CURRENCY_MAX + 1];
  if (strcmp(kind, "exp") == 0) {
    if (money_exponent(S(v, 1)) != N(v, 2)) fail(v, "different exponent");
  } else if (strcmp(kind, "parse") == 0) {
    int ok = money_parse(S(v, 1), N(v, 2), &got);
    if (is_null(v, 3)) {
      if (ok) fail(v, "a value");
    } else {
      expect(v, S(v, 3), ok ? MONEY_OK : MONEY_INVALID, got);
    }
  } else if (strcmp(kind, "format") == 0) {
    char out[64];
    const char *group = ",";
    const char *decimal = ".";
    if (v->len > 4) {
      group = S(&v->items[4], 0);
      decimal = S(&v->items[4], 1);
    }
    status = I(S(v, 1), &x[0]) ? MONEY_OK : MONEY_OVERFLOW;
    if (status == MONEY_OK &&
        money_format(out, sizeof out, x[0], N(v, 2), group, decimal) >=
            sizeof out)
      status = MONEY_INVALID;
    expect_text(v, S(v, 3), status, out);
  } else if (strcmp(kind, "add") == 0 || strcmp(kind, "mul") == 0) {
    static const size_t slots[] = {1, 2};
    status = operands(v, slots, 2, x);
    if (status == MONEY_OK)
      status = kind[0] == 'a' ? money_add(x[0], x[1], &got)
                              : money_mul(x[0], x[1], &got);
    expect(v, S(v, 3), status, got);
  } else if (strcmp(kind, "div") == 0) {
    static const size_t slots[] = {1, 2};
    status = operands(v, slots, 2, x);
    if (status == MONEY_OK)
      status = money_div_round(x[0], x[1], mode_of(S(v, 3)), &got);
    expect(v, S(v, 4), status, got);
  } else if (strcmp(kind, "muldiv") == 0) {
    static const size_t slots[] = {1, 2, 3};
    status = operands(v, slots, 3, x);
    if (status == MONEY_OK)
      status = money_mul_div(x[0], x[1], x[2], mode_of(S(v, 4)), &got);
    expect(v, S(v, 5), status, got);
  } else if (strcmp(kind, "conv") == 0) {
    static const size_t slots[] = {2, 4, 5};
    status = operands(v, slots, 3, x);
    if (status == MONEY_OK)
      status = money_convert(S(v, 1), x[0], S(v, 3), x[1], x[2],
                             mode_of(S(v, 6)), &got);
    expect(v, S(v, 7), status, got);
  } else if (strcmp(kind, "enc") == 0) {
    status = I(S(v, 2), &x[0]) ? MONEY_OK : MONEY_OVERFLOW;
    if (status == MONEY_OK)
      status = money_encode(buf, sizeof buf, S(v, 1), x[0]);
    expect_text(v, S(v, 3), status, buf);
  } else if (strcmp(kind, "dec") == 0) {
    int ok = money_decode(S(v, 1), currency, &x[0]);
    if (ok) money_encode(buf, sizeof buf, currency, x[0]);
    if (is_null(v, 2) ? ok : !ok || strcmp(buf, S(v, 2)) != 0)
      fail(v, ok ? buf : "null");
  } else if (strcmp(kind, "alloc") == 0) {
    run_alloc(v);
  } else if (strcmp(kind, "bps") == 0) {
    run_bps(v);
  } else if (strcmp(kind, "meter") == 0) {
    static const size_t slots[] = {1, 2, 3};
    status = operands(v, slots, 3, x);
    if (status == MONEY_OK)
      status = money_meter(x[0], x[1], x[2], mode_of(S(v, 4)), &got);
    expect(v, S(v, 5), status, got);
  } else if (strcmp(kind, "metersum") == 0) {
    run_metersum(v);
  } else if (strcmp(kind, "toscaled") == 0) {
    status = I(S(v, 2), &x[0]) ? MONEY_OK : MONEY_OVERFLOW;
    if (status == MONEY_OK)
      status = money_to_scaled(S(v, 1), x[0], N(v, 3), &got);
    expect(v, S(v, 4), status, got);
  } else if (strcmp(kind, "fromscaled") == 0) {
    status = I(S(v, 3), &x[0]) ? MONEY_OK : MONEY_OVERFLOW;
    if (status == MONEY_OK)
      status = money_from_scaled(S(v, 1), N(v, 2), x[0], mode_of(S(v, 4)),
                                 &got);
    expect(v, S(v, 5), status, got);
  } else if (strcmp(kind, "scaledenc") == 0) {
    status = I(S(v, 3), &x[0]) ? MONEY_OK : MONEY_OVERFLOW;
    if (status == MONEY_OK)
      status = money_encode_scaled(buf, sizeof buf, S(v, 1), N(v, 2), x[0]);
    expect_text(v, S(v, 4), status, buf);
  } else if (strcmp(kind, "scaleddec") == 0) {
    int scale;
    int ok = money_decode_scaled(S(v, 1), currency, &scale, &x[0]);
    if (ok) money_encode_scaled(buf, sizeof buf, currency, scale, x[0]);
    if (is_null(v, 2) ? ok : !ok || strcmp(buf, S(v, 2)) != 0)
      fail(v, ok ? buf : "null");
  } else if (strcmp(kind, "fold") == 0) {
    run_fold(v);
  } else {
    fail(v, "a declared family with no dispatch");
  }
}

/* --- suites -------------------------------------------------------------- */

/* The index of a declared family, or DECLARED_COUNT when undeclared. */
static size_t declared_index(const char *family) {
  size_t i;
  for (i = 0; i < DECLARED_COUNT; i += 1) {
    if (strcmp(DECLARED[i].family, family) == 0) return i;
  }
  return DECLARED_COUNT;
}

/* The declared version of a family, 0 when undeclared. */
static int declared_version(const char *family) {
  size_t i = declared_index(family);
  return i == DECLARED_COUNT ? 0 : DECLARED[i].version;
}

/* Runs one suite (money or fold): checks versions, then the vectors. */
static int suite(const char *dir, const char *name) {
  char path[1024];
  json families;
  json vectors;
  size_t i;
  size_t j;
  int mismatched = 0;
  snprintf(path, sizeof path, "%s/%s.families.json", dir, name);
  if (!load(path, &families) || families.kind != J_OBJECT) {
    printf("cannot read %s\n", path);
    return 0;
  }
  snprintf(path, sizeof path, "%s/%s.vectors.json", dir, name);
  if (!load(path, &vectors) || vectors.kind != J_ARRAY) {
    printf("cannot read %s\n", path);
    json_free(&families);
    return 0;
  }
  for (i = 0; i < families.len; i += 1) {
    int version = declared_version(families.keys[i]);
    if (version != 0 && version != families.items[i].number) {
      printf("family %s is version %ld in the vectors, %d here\n",
             families.keys[i], families.items[i].number, version);
      mismatched += 1;
    }
  }
  failures += mismatched;
  if (mismatched == 0) {
    for (i = 0; i < families.len; i += 1) {
      const char *family = families.keys[i];
      long skipped = 0;
      for (j = 0; j < vectors.len; j += 1) {
        const json *v = &vectors.items[j];
        if (strcmp(S(v, 0), family) != 0) continue;
        if (declared_version(family) == 0) {
          skipped += 1;
        } else {
          ran += 1;
          ran_by_family[declared_index(family)] += 1;
          run(v);
        }
      }
      if (skipped > 0)
        printf("unsupported family %s (%ld vectors)\n", family, skipped);
    }
    for (j = 0; j < vectors.len; j += 1) {
      const json *v = &vectors.items[j];
      int listed = 0;
      for (i = 0; i < families.len; i += 1) {
        if (strcmp(S(v, 0), families.keys[i]) == 0) listed = 1;
      }
      if (!listed) fail(v, "a family missing from the family map");
    }
  }
  json_free(&families);
  json_free(&vectors);
  return 1;
}

int main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : "out";
  size_t i;
  int read = suite(dir, "money") + suite(dir, "fold");
  if (read != 2) return 1;
  for (i = 0; i < DECLARED_COUNT; i += 1) {
    if (ran_by_family[i] == 0) {
      printf("family %s ran no vectors\n", DECLARED[i].family);
      failures += 1;
    }
  }
  printf("%ld vectors, %ld failures\n", ran, failures);
  return failures > 125 ? 125 : (int)failures;
}
