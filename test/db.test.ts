/**
 * @pwngh/money
 *
 * Copyright (c) Preston Neal
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE.md file in the root directory of this source tree.
 *
 * @license MIT
 */

import test from 'node:test';
import assert from 'node:assert/strict';
import {
  DB_FAMILIES,
  DB_VERSION,
  moneyMysql,
  moneySql,
  proveMysql,
  provePostgres,
  unsupported,
} from '@pwngh/money/db';
import { families, vectors } from '@pwngh/money';

test('db carrier ships both dialects and a version stamp', () => {
  assert.ok(
    moneySql.includes('money.div_round') &&
      moneySql.includes('money.split_bps'),
  );
  assert.ok(moneySql.includes(`select ${DB_VERSION} where not exists`));
  assert.ok(moneyMysql.some((s) => s.includes('money_div_round')));
  assert.ok(moneyMysql.some((s) => s.includes('money_split_bps')));
  assert.ok(
    moneyMysql.some((s) => s.includes(`select ${DB_VERSION} from dual`)),
  );
});

test('prove* fails loudly against a database with no install', async () => {
  const dead = { run: () => Promise.reject(new Error('no such table')) };
  for (const prove of [provePostgres, proveMysql]) {
    const failures = await prove(dead, vectors);
    assert.equal(failures.length, 1);
    assert.match(failures[0] ?? '', /meta version unreadable/);
  }
});

test('unsupported names every family the database does not run, with counts', () => {
  const counts: Record<string, number> = {};
  for (const v of vectors) {
    if (!(v[0] in DB_FAMILIES)) counts[v[0]] = (counts[v[0]] ?? 0) + 1;
  }
  assert.deepEqual(unsupported(vectors), counts);
  assert.deepEqual(unsupported([...vectors, ['future', '1']]), {
    ...counts,
    future: 1,
  });
  for (const [family, version] of Object.entries(DB_FAMILIES)) {
    assert.equal(families[family as keyof typeof families], version);
  }
});

test('prove* fails on a family version mismatch before asking the engine', async () => {
  const dead = { run: () => Promise.reject(new Error('not asked')) };
  for (const prove of [provePostgres, proveMysql]) {
    const failures = await prove(dead, vectors, { ...families, div: 2 });
    assert.deepEqual(failures, [
      'family div is version 2 in the vectors, 1 here',
    ]);
  }
});
