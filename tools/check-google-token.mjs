// Checks the page-text probe that GoogleSignIn.cpp runs in the WebView2 pane,
// without a browser and without a Google account.
//
// The script text is extracted from the C++ source rather than copied, so this
// cannot drift from what actually runs: edit the C++ and this check follows. It
// is a JavaScript check because the thing being checked is JavaScript; the C++
// suites cannot load it.
//
//   node tools/check-google-token.mjs
//
// What it proves: the probe returns the token whether the JSON reply landed in
// the top document or in a same-origin frame, tolerates a cross-origin frame
// whose contentDocument throws, and returns empty text on a page with nothing on
// it (the login form), which is what keeps the per-frame poll a no-op.
// What it does not prove: that WebView2 renders the live reply in either place.

import { readFileSync } from 'node:fs';

const source = readFileSync(new URL('../src/UI/Login/GoogleSignIn.cpp', import.meta.url), 'utf8');
const declaration = source.indexOf('kPageTextProbe[]');
const start = source.indexOf('=', declaration);
const end = source.indexOf(';\n', start);
if (declaration < 0 || start < 0 || end < 0) {
    console.error('the page-text probe could not be located in GoogleSignIn.cpp');
    process.exit(1);
}

const literals = (text) => {
    const out = [];
    const re = /L"((?:[^"\\]|\\.)*)"/g;
    let match;
    while ((match = re.exec(text)) !== null) {
        out.push(match[1].replace(/\\"/g, '"').replace(/\\\\/g, '\\'));
    }
    return out.join('');
};

const probeSource = literals(source.slice(start, end));
if (!probeSource.includes('querySelectorAll')) {
    console.error('the extracted probe does not read frames; was the C++ literal reformatted?');
    process.exit(1);
}
const probe = new Function('document', `return ${probeSource};`);

/// A stand-in for the rendered reply: `text` in the top document and one text
/// per frame, where a `null` entry is a cross-origin frame (contentDocument
/// throws, which is what a browser does).
function fakePage(text, frameTexts = []) {
    const body = (value) => ({ body: { innerText: value, textContent: value } });
    const frames = frameTexts.map((value) => {
        if (value === null) {
            return {
                get contentDocument() {
                    throw new Error('cross-origin');
                },
            };
        }
        return { contentDocument: body(value) };
    });
    return {
        body: { innerText: text, textContent: text },
        querySelectorAll(selector) {
            return selector === 'iframe' ? frames : [];
        },
    };
}

const tokenReply =
    '{"status":"success","message":"Account Validated.","token":"AbC123","accountType":"google","accountAge":2}';

const cases = [
    ['token in the top document', fakePage(tokenReply), tokenReply],
    ['token in a same-origin frame', fakePage('', [tokenReply]), tokenReply],
    ['empty frame before the reply', fakePage('', ['', tokenReply]), tokenReply],
    ['cross-origin frame is skipped', fakePage('', [null, tokenReply]), tokenReply],
    ['login form carries no token key', fakePage('Grow ID\nPassword\nLog in'), null],
];

let failed = 0;
for (const [name, page, expected] of cases) {
    const actual = probe(page) ?? '';
    // `null` expects the page text but no token in it: the probe returns what is
    // on screen, and the C++ extractor is what decides whether a token is there.
    const ok = expected === null ? !actual.includes('"token"') : actual.includes(expected);
    if (!ok) {
        failed += 1;
        console.error(`FAIL ${name}: got ${JSON.stringify(actual).slice(0, 120)}`);
    } else {
        console.log(`ok   ${name}`);
    }
}

// The token the pane stores must be the JSON string value, not the page text:
// the C++ extractor requires the key to be followed by a colon and a quote, so
// the joined document must keep that adjacency for it to find anything.
if (!probe(fakePage('', [tokenReply])).includes('"token":"')) {
    failed += 1;
    console.error('FAIL the joined text does not keep "token":" adjacent');
}

console.log(failed === 0 ? 'passed' : `${failed} failed`);
process.exit(failed === 0 ? 0 : 1);
