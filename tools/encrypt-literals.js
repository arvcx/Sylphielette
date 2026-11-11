// Rewrites the string literals of a source tree into encrypted blobs.
//
// The git tree keeps the plain literals: this runs on a copy, and only the
// protected build compiles the copy. The normal Release build is untouched,
// and the sources stay readable for whoever maintains them.
//
// What it produces, for one literal:
//
//     "place-break"   ->   zephyr::core::enc::d<41>("\260\313...", 11, 0x8f2a13c7u)
//
// The bytes are the literal XORed with a per-literal keystream (the same
// function lives in src/Core/EncryptedString.hpp, which is what decodes them
// at runtime into a per-literal static string).
//
// Usage:
//   node tools/encrypt-literals.js --out <shadow dir> --root <repo root> \
//        --files "a.cpp;b.cpp" [--report <file>]
//
// The tag is unique per literal across the whole run, so two literals never
// share a decode slot. The order of --files decides the numbering, so the
// same input always produces the same output.

const fs = require('node:fs');
const path = require('node:path');

function parseArgs(argv) {
    const out = { out: '', root: process.cwd(), files: [], report: '' };
    for (let i = 2; i < argv.length; i++) {
        const a = argv[i];
        if (a === '--out') out.out = argv[++i];
        else if (a === '--root') out.root = argv[++i];
        else if (a === '--report') out.report = argv[++i];
        else if (a === '--files') out.files = argv[++i].split(';').filter(Boolean);
        else { console.error(`unknown argument ${a}`); process.exit(2); }
    }
    if (!out.out || out.files.length === 0) {
        console.error('usage: node tools/encrypt-literals.js --out <dir> --root <root> --files "a;b"');
        process.exit(2);
    }
    return out;
}

// --- the lexer -------------------------------------------------------------

const IDENT = /[A-Za-z0-9_]/;

// Decodes the body of a narrow string literal (without the quotes).
function decodeBody(body) {
    const bytes = [];
    let i = 0;
    while (i < body.length) {
        const c = body[i];
        if (c !== '\\') {
            const cp = body.codePointAt(i);
            if (cp > 0x7f) {
                const s = String.fromCodePoint(cp);
                for (const b of Buffer.from(s, 'utf8')) bytes.push(b);
                i += s.length;
            } else {
                bytes.push(c.charCodeAt(0));
                i += 1;
            }
            continue;
        }
        i += 1;
        const e = body[i];
        i += 1;
        switch (e) {
            case 'n': bytes.push(0x0a); break;
            case 't': bytes.push(0x09); break;
            case 'r': bytes.push(0x0d); break;
            case '0': case '1': case '2': case '3':
            case '4': case '5': case '6': case '7': {
                let v = e.charCodeAt(0) - 48;
                let count = 1;
                while (count < 3 && i < body.length && body[i] >= '0' && body[i] <= '7') {
                    v = v * 8 + (body.charCodeAt(i) - 48);
                    i += 1;
                    count += 1;
                }
                bytes.push(v & 0xff);
                break;
            }
            case 'x': {
                let v = 0;
                while (i < body.length && /[0-9a-fA-F]/.test(body[i])) {
                    v = v * 16 + parseInt(body[i], 16);
                    i += 1;
                }
                bytes.push(v & 0xff);
                break;
            }
            case 'u': case 'U': {
                const want = e === 'u' ? 4 : 8;
                let v = 0;
                let count = 0;
                while (count < want && i < body.length && /[0-9a-fA-F]/.test(body[i])) {
                    v = v * 16 + parseInt(body[i], 16);
                    i += 1;
                    count += 1;
                }
                for (const b of Buffer.from(String.fromCodePoint(v), 'utf8')) bytes.push(b);
                break;
            }
            case '\\': bytes.push(0x5c); break;
            case '"': bytes.push(0x22); break;
            case '\'': bytes.push(0x27); break;
            case '?': bytes.push(0x3f); break;
            default: bytes.push(e.charCodeAt(0) & 0xff); break;
        }
    }
    return Buffer.from(bytes);
}

// Finds the narrow string literals of a file. Wide, char8_t and raw literals
// are left alone: the decoder hands back a `const char*`, so the types would
// not match.
//
// The scan also keeps track of the braces, because a literal in a braced
// initialiser has to be judged by the *declaration* that owns the braces
// ("constexpr EventAlias kEventAliases[] = { {"onPacket", ...} }"): the
// keyword sits outside the inner braces, and a nested brace must not hide it.
function scanLiterals(text) {
    const found = [];
    const braces = [];          // the open braces, innermost last
    let boundaryAny = 0;        // after the last ';' or '}' seen
    const n = text.length;
    let i = 0;
    let lineStart = 0;

    const enclosingInit = () => {
        // The innermost open brace that initialises something. The innermost
        // one is the one that owns the literal; an outer brace can be a
        // lambda body that happens to follow an '='.
        for (let k = braces.length - 1; k >= 0; k--) if (braces[k].head) return braces[k].head;
        return null;
    };

    while (i < n) {
        const c = text[i];
        if (c === '\n') { i += 1; lineStart = i; continue; }
        if (c === '/' && text[i + 1] === '/') {
            while (i < n && text[i] !== '\n') i += 1;
            continue;
        }
        if (c === '/' && text[i + 1] === '*') {
            i += 2;
            while (i < n && !(text[i] === '*' && text[i + 1] === '/')) {
                if (text[i] === '\n') lineStart = i + 1;
                i += 1;
            }
            i += 2;
            continue;
        }
        if (c === '{') {
            const between = text.slice(boundaryAny, i);
            braces.push({ pos: i, head: between.includes('=') ? between : null });
            i += 1;
            continue;
        }
        if (c === '}') {
            braces.pop();
            boundaryAny = i + 1;
            i += 1;
            continue;
        }
        if (c === ';') { boundaryAny = i + 1; i += 1; continue; }
        if (c === '#' && text.slice(lineStart, i).trim() === '') {
            // A preprocessor line: its literals are not runtime values.
            while (i < n) {
                if (text[i] === '\\' && (text[i + 1] === '\n' || text[i + 1] === '\r')) { i += 2; continue; }
                if (text[i] === '\n') break;
                i += 1;
            }
            continue;
        }
        if (c === "'") {
            // A character literal. The digit separator (1'000) is not one: it
            // follows a digit, and a character literal does not.
            const previous = i > 0 ? text[i - 1] : '';
            if (!/[0-9]/.test(previous)) {
                let j = i + 1;
                while (j < n) {
                    if (text[j] === '\\') { j += 2; continue; }
                    if (text[j] === "'") { j += 1; break; }
                    if (text[j] === '\n') break;
                    j += 1;
                }
                i = j;
                continue;
            }
            i += 1;
            continue;
        }
        if (c === '"') {
            const start = i;
            i += 1;
            let body = '';
            while (i < n) {
                if (text[i] === '\\') { body += text[i] + (text[i + 1] || ''); i += 2; continue; }
                if (text[i] === '"') break;
                if (text[i] === '\n') break;      // unterminated: not a literal
                body += text[i];
                i += 1;
            }
            if (i < n && text[i] === '"') {
                i += 1;
                found.push({
                    start,
                    end: i,
                    bytes: decodeBody(body),
                    initHead: enclosingInit(),
                    declHead: text.slice(boundaryAny, start),
                });
            }
            continue;
        }
        // A prefixed literal (L"", u"", U"", u8"", R""). Leave them alone.
        if ((c === 'L' || c === 'u' || c === 'U' || c === 'R') && (i === 0 || !IDENT.test(text[i - 1]))) {
            let j = i + 1;
            if (c === 'u' && text[j] === '8') j += 1;
            if (text[j] === '"' || (c === 'R' && text[j] === '"')) {
                if (c === 'R') {
                    const d = text.indexOf('(', j);
                    if (d > 0) {
                        const close = ')' + text.slice(j + 1, d) + '"';
                        const end = text.indexOf(close, d);
                        i = end >= 0 ? end + close.length : n;
                        continue;
                    }
                }
                // Skip the whole prefixed literal.
                j += 1;
                while (j < n) {
                    if (text[j] === '\\') { j += 2; continue; }
                    if (text[j] === '"') { j += 1; break; }
                    if (text[j] === '\n') break;
                    j += 1;
                }
                i = j;
                continue;
            }
        }
        i += 1;
    }
    return found;
}

// Two literals separated by whitespace only are one literal in C++.
function isAdjacent(text, from, to) {
    const gap = text.slice(from, to);
    const stripped = gap.replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/[^\n]*/g, '');
    return stripped.trim() === '';
}

function merge(literals, text) {
    const groups = [];
    for (const lit of literals) {
        const last = groups[groups.length - 1];
        if (last && isAdjacent(text, last.end, lit.start)) {
            last.bytes = Buffer.concat([last.bytes, lit.bytes]);
            last.end = lit.end;
        } else {
            groups.push({
                start: lit.start,
                end: lit.end,
                bytes: Buffer.from(lit.bytes),
                initHead: lit.initHead,
                declHead: lit.declHead,
            });
        }
    }
    return groups;
}

// The contexts where a runtime call cannot stand in for a literal.
function skipReason(text, group) {
    const lineStart = text.lastIndexOf('\n', group.start) + 1;
    const lineEnd = text.indexOf('\n', group.end);
    const line = text.slice(lineStart, lineEnd < 0 ? text.length : lineEnd);
    const before = text.slice(lineStart, group.start);
    // The declaration the literal belongs to. When the literal sits in a
    // braced initialiser, that is the declaration that owns the braces; the
    // keyword that matters ("constexpr EventAlias k[] = {") is outside the
    // inner braces.
    const statementHead = group.initHead !== null && group.initHead !== undefined
        ? group.initHead
        : group.declHead;
    const trimmedHead = statementHead.replace(/\s+$/, '');

    if (/\bconstexpr\b|\bconsteval\b/.test(statementHead)) return 'constexpr';
    if (/\bstatic_assert\b/.test(line)) return 'static_assert';
    // An attribute argument has to be a literal (the annotation names the
    // obfuscation pass, it is not a runtime value).
    const window = text.slice(Math.max(0, group.start - 60), group.start).replace(/\s+/g, ' ');
    if (/annotate\s*\([^)]*$/.test(window)) return 'attribute argument';
    // A linkage specifier (extern "C") and an asm label name are not values.
    if (/\bextern$/.test(trimmedHead)) return 'linkage specifier';
    if (/\basm$/.test(trimmedHead)) return 'asm label';
    // Only a literal that *is* the case label has to be a constant. A literal
    // in the statement after the colon is an ordinary value.
    if (/\bcase\b[\w:\s]*:\s*$/.test(before)) return 'case label';
    if (/\bsizeof\s*\(\s*$/.test(before)) return 'sizeof';
    if (/\balignas\s*$/.test(before)) return 'alignas';

    const after = text.slice(group.end);
    if (/^\s*\[/.test(after)) return 'indexed literal';
    // A user-defined literal suffix ("x"s) belongs to the literal.
    if (/^\s*[A-Za-z_]/.test(after)) return 'literal suffix';

    // A literal that takes part in a '+' concatenation: the decoder hands back
    // a const char*, and "a" + ptr is not an expression C++ accepts. Such a
    // literal is decoded as a string instead, which concatenates. ("+=" is
    // not a concatenation: a string does accept a const char* on the right of
    // it.)
    const beforeTrim = before.replace(/\s+$/, '');
    if (/[^+\s]\+$/.test(beforeTrim)) return 'CONCAT';
    if (/^\s*\+[^=]/.test(after)) return 'CONCAT';

    // The address of a literal has to stay a literal.
    if (beforeTrim.endsWith('&')) return 'address of literal';

    // A character array *declaration* initialised from a literal needs a real
    // array, not a pointer: char buf[512] = "..." . An array of pointers
    // (const char* names[] = { ... }) is fine, and so is an element
    // assignment (buf[i] = "...").
    if (/\b(?:char|wchar_t)\s+\w+\s*\[\s*[A-Za-z0-9_]*\s*\]\s*=\s*$/.test(statementHead)) return 'array initialiser';
    if (/[A-Za-z0-9_)\]]$/.test(beforeTrim) && !/[=,(+\-*/%?:!<>|&^~[]$/.test(beforeTrim.slice(-1))) {
        // Something like `foo"bar"` is not valid C++ anyway; nothing to do.
    }
    return null;
}

// --- the keystream (must match src/Core/EncryptedString.hpp) ---------------

function keystreamByte(key, index) {
    let x = (key + Math.imul(index, 0x9E3779B9)) >>> 0;
    x = (x ^ (x >>> 16)) >>> 0;
    x = Math.imul(x, 0x7feb352d) >>> 0;
    x = (x ^ (x >>> 15)) >>> 0;
    x = Math.imul(x, 0x846ca68b) >>> 0;
    x = (x ^ (x >>> 16)) >>> 0;
    return x & 0xFF;
}

// A reproducible per-literal key: the same input always gives the same
// binary, which is what /Brepro promises for the rest of the build.
function makeKey(seed, index) {
    let h = (seed ^ Math.imul(index + 1, 0x9E3779B1)) >>> 0;
    h = (h ^ (h >>> 15)) >>> 0;
    h = Math.imul(h, 0x2c1b3c6d) >>> 0;
    h = (h ^ (h >>> 12)) >>> 0;
    return h >>> 0;
}

function octalEscape(bytes) {
    let out = '';
    for (const b of bytes) out += '\\' + b.toString(8).padStart(3, '0');
    return out;
}

function transform(text, tagBase, seed) {
    const groups = merge(scanLiterals(text), text);
    const pieces = [];
    const skipped = [];
    let cursor = 0;
    let tag = tagBase;
    let index = 0;

    for (const g of groups) {
        const reason = skipReason(text, g);
        const concat = reason === 'CONCAT';
        if (reason && !concat) {
            skipped.push({ reason, sample: text.slice(g.start, Math.min(g.end, g.start + 40)) });
            continue;
        }
        if (g.bytes.length === 0) continue;
        const key = makeKey(seed, index++);
        const cipher = Buffer.from(g.bytes.map((b, i) => b ^ keystreamByte(key, i)));
        // A literal in a concatenation is decoded as a string: "a" + b needs
        // a string on the left, and the pointer form is not concatenable.
        const form = concat ? 's' : 'd';
        const replacement = `zephyr::core::enc::${form}<${tag}>("${octalEscape(cipher)}", ${g.bytes.length}, 0x${key.toString(16)}u)`;
        pieces.push(text.slice(cursor, g.start));
        pieces.push(replacement);
        cursor = g.end;
        tag += 1;
    }
    pieces.push(text.slice(cursor));

    let out = pieces.join('');
    // The decoder has to be visible in the rewritten file. A byte order mark
    // has to stay the first thing in the file, so the include goes after it.
    if (!/#include\s+"Core\/EncryptedString\.hpp"/.test(out)) {
        const pragma = out.match(/^\s*#pragma once[^\n]*\n/m);
        let at = pragma ? pragma.index + pragma[0].length : 0;
        if (out.charCodeAt(0) === 0xFEFF) at = Math.max(at, 1);
        out = out.slice(0, at) + '#include "Core/EncryptedString.hpp"\n' + out.slice(at);
    }
    return { out, tag, encrypted: index, skipped };
}

// --- the run ---------------------------------------------------------------

const args = parseArgs(process.argv);
const tagSeed = 0x5eed1234;
let tag = 1;
const report = { files: [], encrypted: 0, skipped: [] };

for (const rel of args.files) {
    const src = path.join(args.root, rel);
    const dst = path.join(args.out, rel);
    const text = fs.readFileSync(src, 'utf8');
    const result = transform(text, tag, tagSeed);
    tag = result.tag;
    fs.mkdirSync(path.dirname(dst), { recursive: true });
    // A compiler process that is still shutting down can hold the old file
    // open; the write is retried rather than lost.
    let written = false;
    for (let attempt = 0; attempt < 5 && !written; attempt++) {
        try {
            fs.writeFileSync(dst, result.out, 'utf8');
            written = true;
        } catch (e) {
            if (e.code !== 'EBUSY' && e.code !== 'EPERM') throw e;
            const wait = Date.now() + 400;
            while (Date.now() < wait) { /* a short spin, the handle frees itself */ }
        }
    }
    if (!written) throw new Error(`could not write ${dst}: the file is locked`);
    report.encrypted += result.encrypted;
    for (const s of result.skipped) {
        report.skipped.push({ file: rel, reason: s.reason, sample: s.sample });
    }
    report.files.push({ file: rel, encrypted: result.encrypted, skipped: result.skipped.length });
}

if (args.report) fs.writeFileSync(args.report, JSON.stringify(report, null, 2));
console.log(`encrypted ${report.encrypted} literal(s) in ${report.files.length} file(s)`);
const byReason = {};
for (const s of report.skipped) {
    if (!byReason[s.reason]) byReason[s.reason] = [];
    byReason[s.reason].push(s);
}
for (const [reason, list] of Object.entries(byReason).sort((a, b) => b[1].length - a[1].length)) {
    console.log(`  skipped ${String(list.length).padStart(4)}  ${reason}`);
    for (const s of list.slice(0, 3)) {
        console.log(`            ${s.file}: ${JSON.stringify(s.sample.slice(0, 60))}`);
    }
}
