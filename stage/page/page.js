const $ = (id) => document.getElementById(id);
const show = JSON.parse($('show').textContent), art = JSON.parse($('props').textContent), SPEEDS = [10, 20, 40, 80];
const still = matchMedia('(prefers-reduced-motion: reduce)').matches;
const PLANS_TEXT = {
  seen: ['Wait for the gap', 'Fetch a piece when the audience can see it’s missing.', '--seen'],
  near: ['Whatever’s nearest', 'Fetch the closest missing piece, in front or behind.', '--near'],
  ahead: ['Whatever’s coming', 'Look where the actor is heading, and fetch that first.', '--ahead'],
};
const TALL = { avocado: 3.1, fish: 1.7, boombox: 2.3, corset: 3.3, teacup: 1.6, flowers: 3.1, lantern: 5.1, chair: 2.6, car: 1.7, bottle: 3.3, monkey: 2, skull: 2.7 };
let plan = 'seen', room = 50, speed = 1, s, pace = 0, script = null, frame = 0, last = 0, stride = 0;
const mb = (b) => `${(b / 1e6).toFixed(b < 1e6 ? 1 : 0)} MB`, choice = (p, r) => ({ plan: p, room: r * 1e6, speed: SPEEDS[speed] * 1e4 });

const pictures = await Promise.all(show.kinds.map(async (k) => { const i = new Image(); i.src = `data:image/webp;base64,${art[k.name]}`; await i.decode(); return i; }));

function hill(c, x0, base, tall, wide, ink) { c.fillStyle = ink; c.beginPath(); c.moveTo(-10, 700); for (let x = -10; x <= 1850; x += 10) c.lineTo(x, base - tall * (0.5 + 0.5 * Math.sin((x + x0) / wide) * Math.cos((x + x0) / (wide * 2.7)))); c.lineTo(1850, 700); c.fill(); }
function actor(c, x, y, way, moving) {
  c.save(); c.translate(x, y); c.scale(way, 1); c.lineCap = c.lineJoin = 'round';
  const a = moving ? Math.sin(stride) : 0.12, line = (points, w, ink) => { c.strokeStyle = ink; c.lineWidth = w; c.beginPath(); points.forEach((p, i) => c[i ? 'lineTo' : 'moveTo'](...p)); c.stroke(); };
  for (const [w, dress] of [[22, false], [13, true]]) {
    const ink = (k) => (dress ? k : '#fff');
    line([[0, -88], [26 * a + 4, -46], [40 * a - (a > 0 ? 0 : 14), 0]], w, ink('#1b1330')); line([[0, -88], [-26 * a + 4, -46], [-40 * a - (a < 0 ? 0 : 14), 0]], w, ink('#1b1330'));
    line([[0, -88], [3, -150]], w * 1.9, ink('#1b1330')); line([[2, -146], [-24 * a, -112], [-22 * a + 14, -88]], w, ink('#2e2150')); line([[2, -146], [24 * a + 10, -114], [30 * a + 30, -92]], w, ink('#2e2150'));
    c.fillStyle = ink('#f3c19b'); c.beginPath(); c.arc(7, -182, dress ? 21 : 26, 0, 7); c.fill();
    c.fillStyle = ink('#1b1330'); const g = dress ? 0 : 5; c.fillRect(-22 - g, -205 - g, 58 + 2 * g, 9 + 2 * g); c.fillRect(-13 - g, -246 - g, 38 + 2 * g, 44 + 2 * g);
    if (dress) { c.fillStyle = '#f6bf45'; c.fillRect(-13, -213, 38, 9); }
  }
  c.restore();
}
function draw() {
  const c = $('stage').getContext('2d'), at = s.at, px = (x) => 920 + (x - at) / 10, floor = 560;
  const sky = c.createLinearGradient(0, 0, 0, floor); sky.addColorStop(0, '#8fc8e8'); sky.addColorStop(1, '#fde7c4'); c.fillStyle = sky; c.fillRect(0, 0, 1840, 700);
  for (let i = 0; i < 9; i++) { const x = ((((i * 420 - at / 60) % 2500) + 2500) % 2500) - 300, y = 70 + ((i * 53) % 130); c.fillStyle = '#fff'; for (const [dx, dy, r] of [[0, 0, 34], [38, -14, 44], [84, 0, 36], [42, 12, 40]]) { c.beginPath(); c.arc(x + dx, y + dy, r, 0, 7); c.fill(); } }
  hill(c, at / 45, 520, 190, 260, '#b9d59a'); hill(c, at / 25 + 900, 570, 150, 190, '#7fb77e');
  c.fillStyle = '#c98a4b'; c.fillRect(0, floor, 1840, 140); c.strokeStyle = '#a86c33'; c.lineWidth = 4;
  for (let k = -14; k < 34; k++) { const x = px(Math.floor(at / 1000) * 1000 + k * 1000 - 9000); c.beginPath(); c.moveTo(920 + (x - 920) * 0.98, floor); c.lineTo(920 + (x - 920) * 1.22, 700); c.stroke(); }
  for (const p of show.street) {
    const x = px(p.x), pic = pictures[p.kind], h = TALL[show.kinds[p.kind].name] * 100, w = (h * pic.width) / pic.height;
    if (x < -w || x > 1840 + w) continue;
    if (s.ready.has(p.kind)) {
      c.fillStyle = 'rgba(60,25,10,.28)'; c.beginPath(); c.ellipse(x, floor + 34, w * 0.48, 15, 0, 0, 7); c.fill(); c.drawImage(pic, x - w / 2, floor + 38 - h, w, h);
    } else {
      // Tape on the floor marks where a missing piece should stand.
      c.strokeStyle = '#a3122f'; c.lineWidth = 6; c.setLineDash([18, 13]); c.strokeRect(x - w / 2, floor + 38 - h, w, h); c.setLineDash([]);
      c.lineWidth = 13; c.beginPath(); c.moveTo(x - 38, floor + 22); c.lineTo(x + 38, floor + 56); c.moveTo(x + 38, floor + 22); c.lineTo(x - 38, floor + 56); c.stroke();
    }
  }
  actor(c, 920, floor + 78, s.way, pace || script);
  for (let x = 40; x < 1840; x += 88) { c.fillStyle = '#5b2a12'; c.fillRect(x - 27, 686, 54, 14); c.fillStyle = '#ffe9a3'; c.beginPath(); c.arc(x, 688, 19, Math.PI, 0); c.fill(); }
  c.fillStyle = 'rgba(74,7,22,.93)'; for (const [x, w] of [[0, 920 - HALF / 10], [920 + HALF / 10, 920 - HALF / 10]]) c.fillRect(x, 0, w, 700);
  $('stage').setAttribute('aria-label', `The actor is ${(at / 1000).toFixed(0)} metres along the street.`);
}
let shelfKey = '';
function backstage() {
  const key = [...s.ready].join() + '|' + s.busy?.kind + '|' + s.room;
  if (key !== shelfKey) {
    shelfKey = key;
    $('shelf').innerHTML = [...s.ready].map((k) => `<div style="width:${(100 * show.kinds[k].bytes) / s.room}%"><img src="${pictures[k].src}" alt="${show.kinds[k].name}"></div>`).join('') + (s.busy ? `<div class="now" style="width:${(100 * show.kinds[s.busy.kind].bytes) / s.room}%"><img src="${pictures[s.busy.kind].src}" alt=""></div>` : '');
  }
  $('hands').textContent = s.busy ? `Fetching the ${show.kinds[s.busy.kind].name}, ${mb(show.kinds[s.busy.kind].bytes)}. ${Math.floor((100 * s.busy.got) / show.kinds[s.busy.kind].bytes)}% here.` : `Hands free. The room is holding ${mb(s.used)} of ${mb(s.room)}.`;
  $('bare').textContent = `${(s.bare / 100).toFixed(1)} s`;
}
function reset() { s = open(show, choice(plan, room)); }
function tick() {
  if (script) { const n = script.next(); if (n.done) { script = null; $('play').textContent = 'Play it again'; return; } step(s, ...n.value); }
  else step(s, Math.max(0, Math.min(198000, s.at + pace)), pace ? Math.sign(pace) : s.way);
}
function loop(t) {
  const due = Math.min(12, Math.round((t - last) / 10)); last += due * 10; if (t - last > 200) last = t;
  const was = s.at; for (let i = 0; i < due; i++) tick();
  stride += Math.abs(s.at - was) / 260; draw(); backstage(); frame = requestAnimationFrame(loop);
}
function play() { reset(); pace = 0; script = walk(show.script); $('play').textContent = 'Start over'; }

const times = {};
const time = (p, r) => (times[`${p}${r}${speed}`] ??= perform(show, choice(p, r)));
function results() {
  $('plans').innerHTML = PLANS.map((p) => { const [name, note, ink] = PLANS_TEXT[p]; return `<button data-plan="${p}" style="--c:var(${ink})" aria-pressed="${p === plan}"><b>${name}</b><span>${note}</span><i>${(time(p, room).bare / 100).toFixed(1)} s<small>of gaps</small></i></button>`; }).join('');
  $('roomText').textContent = `Back room holds ${room} MB`; $('speedText').textContent = `Fetches ${SPEEDS[speed]} MB a second`;
  const rooms = []; for (let r = 40; r <= 100; r += 5) rooms.push(r);
  const top = Math.max(...rooms.map((r) => time('seen', r).bare)) / 100, x = (r) => 60 + ((r - 40) / 60) * 560, y = (v) => 340 - (v / top) * 300, grid = [2, 5, 10, 20].find((g) => top / g <= 4.5) || 10;
  let svg = ''; for (let v = 0; v <= top; v += grid) svg += `<path d="M60 ${y(v)}H620" stroke="#e9bfbd"/><text x="50" y="${y(v) + 5}" text-anchor="end">${v} s</text>`;
  for (const r of [40, 60, 80, 100]) svg += `<text x="${x(r)}" y="368" text-anchor="middle">${r} MB</text>`;
  svg += `<path d="M${x(room)} 30V340" stroke="#2a0f16" stroke-width="2" stroke-dasharray="4 5"/>`;
  PLANS.forEach((p) => { const ink = `var(${PLANS_TEXT[p][2]})`; svg += `<path d="M${rooms.map((r) => `${x(r)} ${y(time(p, r).bare / 100).toFixed(1)}`).join('L')}" fill="none" stroke="${ink}" stroke-width="6" stroke-linejoin="round"/>`; });
  const ends = PLANS.map((p) => [p, y(time(p, 40).bare / 100)]);
  svg += PLANS.map((p, i) => `<path d="M${380} ${44 + i * 27}h34" stroke="var(${PLANS_TEXT[p][2]})" stroke-width="7"/><text x="424" y="${49 + i * 27}">${PLANS_TEXT[p][0]}</text>`).join('');
  $('chart').innerHTML = svg; $('chart').setAttribute('aria-label', 'Seconds of gaps for each back room size');
  const a = time('seen', room).bare / 100, b = time('ahead', room).bare / 100, need = rooms.find((r) => time('seen', r).bare / 100 <= b);
  $('moral').textContent = b < a ? `With ${room} MB, thinking ahead cuts the gaps from ${a.toFixed(1)} seconds to ${b.toFixed(1)}. ${need ? `Waiting for the gap would need ${need} MB to match that.` : 'Waiting for the gap can’t match that at any size here, even when everything fits.'}` : 'Here they come out the same.';
}
document.addEventListener('click', (e) => { const b = e.target.closest('[data-plan]'); if (b) { plan = b.dataset.plan; results(); play(); document.querySelector(`[data-plan=${plan}]`).focus(); } });
$('play').onclick = play;
$('room').oninput = () => { room = +$('room').value; results(); play(); }; $('speed').oninput = () => { speed = +$('speed').value; results(); play(); };
const go = (v) => { if (script) { script = null; $('play').textContent = 'Play the show'; } pace = v; };
document.querySelectorAll('[data-pace]').forEach((b) => { b.onpointerdown = () => go(+b.dataset.pace); b.onpointerup = b.onpointerleave = b.onpointercancel = () => { if (!script) pace = 0; }; b.onkeydown = (e) => { if (e.key === 'Enter' || e.key === ' ') go(+b.dataset.pace); }; b.onkeyup = () => go(0); });
$('room').value = room; $('speed').value = speed; $('total').textContent = mb(show.kinds.reduce((t, k) => t + k.bytes, 0)); $('long').textContent = `${show.script.reduce((t, [n]) => t + n, 0) / 100} seconds`;
reset(); step(s, 0, 1); results(); draw(); backstage();
if (!still) { play(); last = performance.now(); frame = requestAnimationFrame(loop); }
else { $('play').onclick = () => { play(); for (const v of script) step(s, ...v); script = null; draw(); backstage(); }; document.querySelectorAll('[data-pace]').forEach((b) => { b.onclick = () => { for (let i = 0; i < 50; i++) step(s, Math.max(0, s.at + +b.dataset.pace), Math.sign(b.dataset.pace)); draw(); backstage(); }; }); }
window.theatre = { at: (n, p = plan) => { cancelAnimationFrame(frame); plan = p; results(); reset(); script = walk(show.script); for (let i = 0; i < n; i++) step(s, ...script.next().value); stride = n / 6; draw(); backstage(); } };
