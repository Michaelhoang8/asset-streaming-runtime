// A long street and a small backstage. Everything is whole numbers, so any language gets the same answer.
// Distances are millimetres, sizes are bytes and a tick is 10 ms.

export const HALF = 8000; // how far the audience sees to each side of the actor
export const REACH = 45000; // how far ahead the stagehands think
export const PLANS = ['seen', 'near', 'ahead'];
const NEVER = 1e9;

// What a kind of scenery is worth right now. Lower is more urgent.
function urgency(show, plan, kind, at, way) {
  let best = NEVER;
  for (const place of show.street) {
    if (place.kind !== kind) continue;
    const off = place.x - at, far = Math.abs(off);
    if (far <= HALF) { best = Math.min(best, far); continue; }
    if (plan === 'seen' || far > REACH) continue;
    best = Math.min(best, plan === 'ahead' && off * way < 0 ? far * 3 : far);
  }
  return best;
}

export function open(show, { plan, room, speed }) {
  return { show, plan, room, speed, ready: new Set(), busy: null, used: 0, tick: 0, bare: 0, fetched: 0, dropped: 0, at: 0, way: 1 };
}

// One tick with the actor somewhere, facing some way.
export function step(s, at, way) {
  const { show, plan } = s, kinds = show.kinds, worth = kinds.map((_, k) => urgency(show, plan, k, at, way));
  s.at = at; s.way = way; s.tick++;
  const seen = (k) => worth[k] <= HALF, missing = kinds.map((_, k) => k).filter((k) => seen(k) && !s.ready.has(k));
  // Put down what's in hand if something on stage is missing.
  if (s.busy && !seen(s.busy.kind) && missing.length) { s.used -= kinds[s.busy.kind].bytes; s.busy = null; s.dropped++; }
  if (!s.busy) {
    let next = -1;
    kinds.forEach((_, k) => { if (!s.ready.has(k) && worth[k] < NEVER && (next < 0 || worth[k] < worth[next])) next = k; });
    if (next >= 0) {
      // Make room by sending back whatever matters least, as long as it matters less.
      const out = [];
      let used = s.used;
      while (used + kinds[next].bytes > s.room) {
        let worst = -1;
        for (const k of s.ready) if (!out.includes(k) && !seen(k) && worth[k] > worth[next] && (worst < 0 || worth[k] > worth[worst] || (worth[k] === worth[worst] && k < worst))) worst = k;
        if (worst < 0) break;
        out.push(worst); used -= kinds[worst].bytes;
      }
      if (used + kinds[next].bytes <= s.room) { out.forEach((k) => s.ready.delete(k)); s.used = used + kinds[next].bytes; s.busy = { kind: next, got: 0 }; }
    }
  }
  if (s.busy) {
    const move = Math.min(s.speed, kinds[s.busy.kind].bytes - s.busy.got);
    s.busy.got += move; s.fetched += move;
    if (s.busy.got === kinds[s.busy.kind].bytes) { s.ready.add(s.busy.kind); s.busy = null; }
  }
  if (kinds.some((_, k) => seen(k) && !s.ready.has(k))) s.bare++;
  return s;
}

// The actor's walk is a list of [ticks, millimetres per tick].
export function* walk(script, from = 0) {
  let at = from, way = 1;
  for (const [ticks, pace] of script) for (let i = 0; i < ticks; i++) { at += pace; if (pace) way = pace > 0 ? 1 : -1; yield [at, way]; }
}
export function perform(show, choice) {
  const s = open(show, choice);
  for (const [at, way] of walk(show.script)) step(s, at, way);
  return { ticks: s.tick, bare: s.bare, fetched: s.fetched, dropped: s.dropped };
}
