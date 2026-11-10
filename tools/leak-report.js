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
const asJson = process.argv.includes('--json');

const buf = fs.readFileSync(path);
const text = buf.toString('latin1');
const strings = [];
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

// The build tree path leaks through the PE debug directory (RSDS record).
const pdb = (text.match(/[A-Za-z]:\\[^\0]{0,140}\.pdb/i) || [])[0] || null;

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
  for (const g of groups) {
    console.log(`  ${g.name.padEnd(10)} ${String(g.count).padStart(4)}`);
    for (const e of g.examples) console.log(`      ${JSON.stringify(e)}`);
  }
  console.log(`pdb path    ${pdb ? JSON.stringify(pdb) : 'none'}`);
  console.log(report.ok ? 'VERDICT      protected enough for now' : 'VERDICT      still readable');
}

process.exit(report.ok ? 0 : 1);
