// Checks the account-chooser script that GoogleSignIn.cpp builds and runs in the
// WebView2 pane, without a browser and without a Google account.
//
// The script text is extracted from the C++ source rather than copied, so this
// cannot drift from what actually runs: edit the C++ and this check follows. It
// is a JavaScript check because the thing being checked is JavaScript; the C++
// suites cannot load it.
//
//   node tools/check-google-chooser.mjs
//
// What it proves: on a chooser the script always clicks the last account-less
// row ("Use another account"), whatever accounts are listed -- continuing as an
// already signed-in account is what made every sign-in look like the previous
// one -- and on a page with no account rows it reports `identifier` and clicks
// nothing, leaving the email form to the user.
// What it does not prove: that Google's live DOM still looks like this.

import { readFileSync } from 'node:fs';

const source = readFileSync(new URL('../src/UI/Login/GoogleSignIn.cpp', import.meta.url), 'utf8');
const start = source.indexOf('void chooseAccountOrAddNew');
const end = source.indexOf('webview2->ExecuteScript(', start);
if (start < 0 || end < 0) {
    console.error('the chooser script could not be located in GoogleSignIn.cpp');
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

// The script must not depend on a typed email any more: no email is collected,
// so a splice or a match on one is a leftover.
const body = source.slice(start, end);
if (body.includes('escapeJson(') || body.includes('towlower')) {
    console.error('the chooser script still matches a typed email');
    process.exit(1);
}
const script = literals(body);

/// A stand-in for the chooser page: account rows carry data-identifier and are
/// role=link, the last row is the account-less "Use another account".
function fakePage(accounts) {
    const clicked = [];
    const rows = accounts.map((id) => ({
        attrs: { 'data-identifier': id },
        getAttribute(key) {
            return key in this.attrs ? this.attrs[key] : null;
        },
        hasAttribute(key) {
            return key in this.attrs;
        },
        click() {
            clicked.push(this.attrs['data-identifier']);
        },
    }));
    const addNew = {
        attrs: {},
        getAttribute() {
            return null;
        },
        hasAttribute() {
            return false;
        },
        click() {
            clicked.push('use-another-account');
        },
    };
    const links = [...rows, addNew];
    return {
        clicked,
        document: {
            querySelectorAll(selector) {
                if (selector === '[data-identifier]') {
                    return rows;
                }
                if (selector === 'div[role="link"]') {
                    return links;
                }
                return [];
            },
        },
    };
}

const run = (accounts) => {
    const page = fakePage(accounts);
    // eslint-disable-next-line no-new-func -- the point is to run the extracted text
    const answer = new Function('document', `return (${script})`)(page.document);
    return { answer, clicked: page.clicked };
};

const failures = [];
const expect = (label, actual, wanted) => {
    if (actual !== wanted) {
        failures.push(`${label}: expected ${wanted}, got ${actual}`);
    }
};

// 1. Even the account the user signed in with last time is not continued as.
let result = run(['kennofc@gmail.com', 'siuban204@gmail.com']);
expect('chooser', result.answer, 'another');
expect('chooser clicked', result.clicked.join(','), 'use-another-account');

// 2. One signed-in account, still "another".
result = run(['kennofc@gmail.com']);
expect('single account', result.answer, 'another');
expect('single account clicked', result.clicked.join(','), 'use-another-account');

// 3. No account rows: the ordinary email page, so the user types it.
result = run([]);
expect('email page', result.answer, 'identifier');
expect('email page clicked nothing', result.clicked.join(','), '');

if (failures.length > 0) {
    for (const failure of failures) {
        console.error(failure);
    }
    process.exit(1);
}
console.log('google chooser script: 3/3 ok');
