// SPDX-License-Identifier: GPL-3.0-or-later
// The mock server's GET /api/v1/state must match docs/schemas/state.schema.json (checked by tests/state_schema.py).
import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { makeState } from './mock-server.mjs';

const tool = path.join(path.dirname(fileURLToPath(import.meta.url)), '..', '..', 'tests', 'state_schema.py');

for (const scenario of ['normal', 'flaky', 'empty']) {
  test(`mock state matches state.schema.json (${scenario})`, () => {
    const r = spawnSync('python3', [tool], { input: JSON.stringify(makeState(scenario)), encoding: 'utf8' });
    assert.equal(r.status, 0, r.stdout + r.stderr);
  });
}
