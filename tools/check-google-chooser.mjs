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
// What it proves: the script picks the account whose data-identifier equals the
// typed email; otherwise it clicks the last account-less row ("Use another
// account"), which is where a new email is entered; and on a page with no account
// rows it reports `identifier` so the caller falls through to the email form.
// What it does not prove: that Google's live DOM still looks like this.

import { readFileSync } from 'node:fs';

const source = readFileSync(new URL('../src/UI/Login/GoogleSignIn.cpp', import.meta.url), 'utf8');
const start = source.indexOf('void chooseAccountOrAddNew');
const end = source.indexOf('webview2->ExecuteScript(', start);
if (start < 0 || end < 0) {
    console.error('the chooser script could not be located in GoogleSignIn.cpp');
    process.exit(1);
}

// C++ wide string literals concatenate into one JS string, with the email spliced
// in where the source calls escapeJson(wanted).
const parts = source.slice(start, end).split('+ escapeJson(wanted) +');
if (parts.length !== 2) {
    console.error('expected exactly one spliced email literal');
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

// The email is spliced lowercased because the C++ lowercases it first. Checked
// rather than assumed: without the towlower loop the match below is
// case-sensitive and would pick "Use another account" for a typed capital.
if (!source.slice(start, end).includes('towlower')) {
    console.error('GoogleSignIn.cpp no longer lowercases the typed email before the match');
    process.exit(1);
}

const buildScript = (email) => literals(parts[0]) + email.toLowerCase() + literals(parts[1]);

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

const run = (email, accounts) => {
    const page = fakePage(accounts);
    const script = buildScript(email);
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

// 1. The typed account is one of the signed-in ones: pick it, not "another".
let result = run('siuban204@gmail.com', ['kennofc@gmail.com', 'siuban204@gmail.com']);
expect('listed account', result.answer, 'picked');
expect('listed account clicked', result.clicked.join(','), 'siuban204@gmail.com');

// 2. The typed account is not listed: take the last account-less row.
result = run('newbot@gmail.com', ['kennofc@gmail.com', 'siuban204@gmail.com']);
expect('unlisted account', result.answer, 'another');
expect('unlisted account clicked', result.clicked.join(','), 'use-another-account');

// 3. Case is Google's: data-identifier is lowercase, the typed email may not be.
result = run('Siuban204@Gmail.com', ['siuban204@gmail.com']);
expect('case-insensitive match', result.answer, 'picked');
expect('case-insensitive clicked', result.clicked.join(','), 'siuban204@gmail.com');

// 4. No account rows: the ordinary email page, so the caller fills the form.
result = run('newbot@gmail.com', []);
expect('email page', result.answer, 'identifier');
expect('email page clicked nothing', result.clicked.join(','), '');

if (failures.length > 0) {
    for (const failure of failures) {
        console.error(failure);
    }
    process.exit(1);
}
console.log('google chooser script: 4/4 ok');
