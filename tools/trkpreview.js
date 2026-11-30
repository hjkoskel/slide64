// trkpreview: PNG previews of the C64 tracks, as the C64 shows them.
//
// Renders every .trk in a track folder with the shared charset (chars.prg in
// the same folder): multicolour cells from screen + colour RAM and the
// track's three colours. Works for any .trk, converted or hand-made, so the
// previews show exactly what is in the folder. The .trk decoder is the track
// editor's (track64edit.html), so both read files the same way.
//
// Usage: node tools/trkpreview.js <track dir> <out dir> [scale]
const fs = require('fs'), path = require('path'), zlib = require('zlib');

const html = fs.readFileSync(path.join(__dirname, '../track64edit.html'), 'utf8');
const C = new Function('module', html.slice(html.indexOf('const Codec64'), html.indexOf('/* CODEC END */')) + '; return Codec64;')();

const [trackDir, outDir, scaleArg] = process.argv.slice(2);
if (!trackDir || !outDir) { console.error('usage: node tools/trkpreview.js <track dir> <out dir> [scale]'); process.exit(2); }
const scale = Math.max(1, +scaleArg || 2);

/* PNG: RGB, 8 bits, no filter. */
const CRC = new Int32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c; });
function crc32(buf) { let c = -1; for (const b of buf) c = CRC[(c ^ b) & 255] ^ (c >>> 8); return (c ^ -1) >>> 0; }
function chunk(type, data) {
  const out = Buffer.alloc(12 + data.length), td = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  out.writeUInt32BE(data.length, 0); td.copy(out, 4); out.writeUInt32BE(crc32(td), 8 + data.length);
  return out;
}
function png(w, h, rgb) {
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) rgb.copy(raw, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3);
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr),
    chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]);
}

/* The C64 screen of a track: 320x192, as track64edit.html paintCell(). */
function render(t, chars) {
  const W = 320 * scale, H = 192 * scale, rgb = Buffer.alloc(W * H * 3);
  for (let cy = 0; cy < 24; cy++) for (let cx = 0; cx < 40; cx++) {
    const i = cy * 40 + cx, chr = t.screen[i], col = t.colour[i], own = col & 7;
    for (let r = 0; r < 8; r++) {
      const bits = chars[chr * 8 + r];
      for (let px = 0; px < 8; px++) {
        const c = col & 8
          ? (((bits >> (6 - (px & 6))) & 3) === 3 ? own : t.colours[(bits >> (6 - (px & 6))) & 3])
          : ((bits >> (7 - px)) & 1 ? own : t.colours[0]);
        const p = C.PALETTE[c & 15];
        for (let sy = 0; sy < scale; sy++) for (let sx = 0; sx < scale; sx++) {
          const k = (((cy * 8 + r) * scale + sy) * W + (cx * 8 + px) * scale + sx) * 3;
          rgb[k] = p[0]; rgb[k + 1] = p[1]; rgb[k + 2] = p[2];
        }
      }
    }
  }
  return png(W, H, rgb);
}

const charsFile = path.join(trackDir, 'chars.prg');
if (!fs.existsSync(charsFile)) { console.error(charsFile + ' is missing (the shared charset).'); process.exit(1); }
const chars = C.parseChars(new Uint8Array(fs.readFileSync(charsFile)));
fs.mkdirSync(outDir, { recursive: true });
let made = 0, bad = 0;
for (const f of fs.readdirSync(trackDir).filter(f => /\.trk$/i.test(f)).sort()) {
  try {
    const t = C.parseTrack(new Uint8Array(fs.readFileSync(path.join(trackDir, f))));
    fs.writeFileSync(path.join(outDir, f.replace(/\.trk$/i, '.png')), render(t, chars));
    made++;
  } catch (e) { console.error(f + ': ' + e.message + ' (no preview)'); bad++; }
}
console.log(outDir + ': ' + made + ' previews' + (bad ? ', ' + bad + ' unreadable track(s)' : ''));
process.exit(bad ? 1 : 0);
