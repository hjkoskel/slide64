// The editor's original-track import (track64edit.html convertOriginal) must
// produce exactly trackconv's .trk for every track it converted.
const fs = require('fs'), path = require('path');
const html = fs.readFileSync(path.join(__dirname, '../track64edit.html'), 'utf8');
const C = new Function('module', html.slice(html.indexOf('const Codec64'), html.indexOf('/* CODEC END */')) + '; return Codec64;')();
// The Linux port's tree (game data and original tracks): LINUX, else ../linux.
const root = path.resolve(process.env.LINUX || path.join(__dirname, '../../linux'));
const game = C.prepareGameData(new Uint8Array(fs.readFileSync(path.join(root, 'data/SLICKS.DAT'))),
                               new Uint8Array(fs.readFileSync(path.join(root, 'data/SLICKS.000'))));
const chars = C.parseChars(new Uint8Array(fs.readFileSync(path.join(__dirname, '../data/chars.prg'))));
const ssDir = path.join(root, 'tests/replay_data/TRACKS'), out = path.join(__dirname, '../data');
let same = 0, diff = 0, ms = 0;
for (const f of fs.readdirSync(out).filter(f => f.endsWith('.trk')).sort()) {
  const ss = path.join(ssDir, f.replace(/\.trk$/, '.SS'));
  if (!fs.existsSync(ss)) continue;
  const t0 = Date.now();
  const r = C.buildTrack(C.convertOriginal(new Uint8Array(fs.readFileSync(ss)), game, chars).track);
  ms += Date.now() - t0;
  const want = new Uint8Array(fs.readFileSync(path.join(out, f)));
  if (r.length === want.length && r.every((v, i) => v === want[i])) same++;
  else { diff++; let i = 0; while (i < r.length && r[i] === want[i]) i++; console.log('DIFF', f, 'sizes', r.length, want.length, 'first difference at byte', i); }
}
console.log('import: ' + same + ' identical to trackconv, ' + diff + ' different, ' + Math.round(ms / (same + diff)) + ' ms per track');
process.exit(diff ? 1 : 0);
