// Run the show every way and write down what happened. node stage/record.mjs
import { readFileSync, writeFileSync } from 'node:fs';
import { perform, PLANS } from './stage.js';

const show = JSON.parse(readFileSync(new URL('show.json', import.meta.url)));
const out = [];
for (const plan of PLANS) for (const speed of [100000, 200000, 400000, 800000]) for (let room = 40000000; room <= 100000000; room += 5000000) out.push({ plan, speed, room, ...perform(show, { plan, room, speed }) });
writeFileSync(new URL('results.json', import.meta.url), `[\n${out.map((r) => JSON.stringify(r)).join(',\n')}\n]\n`);
