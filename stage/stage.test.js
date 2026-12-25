import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { HALF, open, perform, PLANS, step, walk } from './stage.js';

const read = (name) => JSON.parse(readFileSync(new URL(name, import.meta.url)));
const show = read('show.json'), results = read('results.json');
const run = (plan, room, speed = 200000) => perform(show, { plan, room, speed });

test('the back room never overflows, and nothing on stage is sent away', () => {
  for (const plan of PLANS) {
    const s = open(show, { plan, room: 50000000, speed: 200000 });
    for (const [at, way] of walk(show.script)) {
      const before = new Set(s.ready), onStage = new Set(show.street.filter((p) => Math.abs(p.x - at) <= HALF).map((p) => p.kind));
      step(s, at, way);
      assert.ok(s.used <= s.room);
      const held = [...s.ready].reduce((t, k) => t + show.kinds[k].bytes, 0) + (s.busy ? show.kinds[s.busy.kind].bytes : 0);
      assert.equal(s.used, held);
      for (const k of before) if (!s.ready.has(k)) assert.ok(!onStage.has(k));
    }
  }
});

test('the headline numbers', () => {
  assert.deepEqual(PLANS.map((p) => (run(p, 50000000).bare / 100).toFixed(1)), ['17.4', '2.6', '0.8']);
  assert.equal(run('seen', 50000000).ticks, 6200);
});

test('when everything fits, each piece is fetched once', () => {
  const total = show.kinds.reduce((t, k) => t + k.bytes, 0);
  for (const plan of PLANS) { const r = run(plan, 100000000); assert.equal(r.fetched, total); assert.equal(r.dropped, 0); }
});

test('a faster disk never leaves more gaps when waiting for them', () => {
  for (let room = 40; room <= 100; room += 5) assert.ok(run('seen', room * 1e6, 400000).bare <= run('seen', room * 1e6, 200000).bare);
});

test('a tiny back room fetches nothing it can’t hold', () => {
  const r = run('ahead', 600000);
  assert.ok(r.fetched > 0 && r.fetched % 507608 === 0);
});

test('the written results are what the show does', () => {
  assert.equal(results.length, 156);
  for (const { plan, room, speed, ...r } of results.filter((_, i) => i % 7 === 0)) assert.deepEqual(perform(show, { plan, room, speed }), r);
});
