// Tests the codec of track64edit.html: every converted track must parse and
// rebuild byte for byte (so the editor's RLE equals trackconv.c's), and
// edits must survive a save and reload.
const fs = require('fs'), path = require('path');
const html = fs.readFileSync(path.join(__dirname, '../track64edit.html'), 'utf8');
const src = html.slice(html.indexOf('const Codec64'), html.indexOf('/* CODEC END */'));
const C = new Function('module', src + '; return Codec64;')(undefined);
const dir = path.join(__dirname, '../data');
let ok = 0, bad = 0, warns = {};
for (const f of fs.readdirSync(dir).filter(f => f.endsWith('.trk')).sort()) {
  const b = new Uint8Array(fs.readFileSync(path.join(dir, f)));
  const t = C.parseTrack(b), r = C.buildTrack(t);
  if (r.length === b.length && r.every((v, i) => v === b[i])) ok++; else { bad++; console.log('MISMATCH', f, b.length, r.length); }
  for (const [k, m] of C.validate(t, r.length)) if (k !== 'info') { const key = k + ': ' + m.replace(/\d+/g, 'N'); warns[key] = (warns[key] || 0) + 1; }
}
console.log('round trip: ' + ok + ' identical, ' + bad + ' different');
console.log('checks over all tracks:'); for (const [k, v] of Object.entries(warns).sort((a, b) => b[1] - a[1])) console.log('  ' + v + ' x ' + k);
// edit + reload
const t = C.parseTrack(new Uint8Array(fs.readFileSync(path.join(dir, 'CITY.trk'))));
t.screen[5] = 17; t.colour[5] = 8 | 3; t.map[100] = t.pairs.length; t.pairs.push({ i0: 0x40, i1: 0x0a });
t.checkpoints.push({ x1: 10, y1: 20, x2: 30, y2: 40 }); t.zones.splice(0, 1); t.start.heading = 77; t.colours[2] = 14;
const u = C.parseTrack(C.buildTrack(t));
const same = JSON.stringify([...u.screen, ...u.colour, ...u.map]) === JSON.stringify([...t.screen, ...t.colour, ...t.map]) &&
  JSON.stringify([u.pairs, u.checkpoints, u.zones, u.alternates, u.start, u.colours]) === JSON.stringify([t.pairs, t.checkpoints, t.zones, t.alternates, t.start, t.colours]);
console.log('edit, save, reload: ' + (same ? 'same' : 'DIFFERENT'));
const n = C.newTrack(), nb = C.buildTrack(n);
console.log('new track: ' + nb.length + ' bytes, checks: ' + C.validate(n, nb.length).map(p => p[0]).join(','));
process.exit(bad || !same ? 1 : 0);
