// Counts what a Zephyr binary gives away, before and after it is protected.
//
// The interesting number is not the code size: it is how much of the product's
// *shape* is readable with `strings`. A feature name, a Lua API name, a
// protocol literal or a log message is a line in the binary that says what
// the program does, and no amount of packing hides a string that is stored in
// the clear.
//
// Usage: node tools/leak-report.js <path\to\Zephyr.exe> [--json]
// Exit code 1 when the report is worse than the thresholds below, so the
// pipeline can refuse to call a binary "protected".

const fs = require('node:fs');

const path = process.argv[2];
if (!path) {
  console.error('usage: node tools/leak-report.js <exe> [--json]');
  process.exit(2);
}
if (!fs.existsSync(path)) {
  console.error(`no such file: ${path}`);
  process.exit(2);
}
const asJson = process.argv.includes('--json');

const buf = fs.readFileSync(path);
const text = buf.toString('latin1');const strings = [];
const re = /[\x20-\x7e]{6,}/g;
let m;
while ((m = re.exec(text)) !== null) strings.push(m[0]);

// Each probe is a thing an attacker reads to learn what the product does.
const PROBES = [
  ['pnb', /place and break|place-break|punch budget|break delay/i],
  ['malady', /malady/i],
  ['farm', /auto-farm|autofarm|auto collect|factory/i],
  ['lua api', /\bgetBots?\b|\bgetWorld\b|\bgetTile\b|\bfindPath\b|auto_reconnect|place_break_mask/i],
  ['protocol', /enter_game|join_request|OnSendToServer|TileChangeRequest|invitedWorld/i],
  ['proxy', /SOCKS5_FAILED|socks5_host|shadowban/i],
  ['license', /LICENSE_MALFORMED|LICENSE_INVALID_SIGNATURE|max_bots|activation_url/i],
];

const groups = [];
for (const [name, probe] of PROBES) {
  const hits = strings.filter((s) => probe.test(s));
  groups.push({ name, count: hits.length, examples: hits.slice(0, 3).map((s) => s.slice(0, 70)) });
}

// The build tree path leaks through the PE debug directory (the RSDS record).
// This reads that record instead of grepping the image: a compiler command
// line left in the .rdata (the vendored OpenSSL carries one) is not a path to
// this project's build tree, and the report has to measure what it claims to.
function codeViewPath(b) {
  try {
    if (b.length < 0x40 || b.readUInt16LE(0) !== 0x5a4d) return null;
    const pe = b.readUInt32LE(0x3c);
    if (b.readUInt32LE(pe) !== 0x00004550) return null;
    const opt = pe + 24;
    const magic = b.readUInt16LE(opt);
    const dirBase = opt + (magic === 0x20b ? 112 : 96);
    const debugRva = b.readUInt32LE(dirBase + 6 * 8);
    if (!debugRva) return null;
    // The debug directory is an RVA; find the section that holds it.
    const sections = b.readUInt16LE(pe + 6);
    const optSize = b.readUInt16LE(pe + 20);
    const secBase = opt + optSize;
    let fileOffset = -1;
    for (let i = 0; i < sections; i++) {
      const s = secBase + i * 40;
      const va = b.readUInt32LE(s + 12);
      const rawSize = b.readUInt32LE(s + 16);
      const rawPtr = b.readUInt32LE(s + 20);
      const virtSize = b.readUInt32LE(s + 8);
      if (debugRva >= va && debugRva < va + Math.max(virtSize, rawSize)) {
        fileOffset = rawPtr + (debugRva - va);
        break;
      }
    }
    if (fileOffset < 0) return null;
    const type = b.readUInt32LE(fileOffset + 12);
    const sizeOfData = b.readUInt32LE(fileOffset + 16);
    const pointerToRawData = b.readUInt32LE(fileOffset + 24);
    if (type !== 2 || !sizeOfData) return null;       // 2 = CODEVIEW
    const cv = pointerToRawData;
    if (b.readUInt32LE(cv) !== 0x53445352) return null; // 'RSDS'
    const end = cv + sizeOfData;
    let p = cv + 24;
    while (p < end && b[p] !== 0) p++;
    return b.toString('latin1', cv + 24, p);
  } catch {
    return null;
  }
}
const pdb = codeViewPath(buf);

const total = groups.reduce((n, g) => n + g.count, 0);
const report = {
  file: path,
  bytes: buf.length,
  asciiStrings: strings.length,
  featureStrings: total,
  pdbPath: pdb,
  groups,
};

// A binary that still names its features is not protected, whatever else
// happened to it.
const THRESHOLD = 40;
report.ok = total <= THRESHOLD && !pdb;

if (asJson) {
  console.log(JSON.stringify(report, null, 2));
} else {
  console.log(`file        ${report.file}`);
  console.log(`size        ${report.bytes} bytes`);
  console.log(`strings     ${report.asciiStrings} ascii, ${report.featureStrings} of them name a feature`);
  for (const g of report.groups) {
    console.log(`  ${g.name.padEnd(10)} ${String(g.count).padStart(4)}`);
    for (const e of g.examples) console.log(`      ${JSON.stringify(e)}`);
  }
  console.log(`pdb path    ${pdb ? JSON.stringify(pdb) : 'none'}`);
  console.log(report.ok ? 'VERDICT      protected enough for now' : 'VERDICT      still readable');
}

process.exit(report.ok ? 0 : 1);
