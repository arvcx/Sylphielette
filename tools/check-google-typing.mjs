// Checks the email-typing script that GoogleSignIn.cpp runs in the WebView2
// pane, without a browser and without a Google account.
//
// The script text is extracted from the C++ source, so this cannot drift from
// what actually runs: edit the C++ and this check follows.
//
//   node tools/check-google-typing.mjs
//
// What it proves: every character of the address reaches the field in order,
// each one after a randomised pause (longer after '@' and '.'), through
// `execCommand('insertText')` when it works and the `value` + `input` fallback
// when it does not; the script never submits anything; a field that already
// holds text is left alone ('filled'); a page with no field is reported
// ('noinput') and nothing is typed.
// What it does not prove: that Google's live DOM still matches those selectors,
// or how the browser paces real timers. The actual random delay is asserted by
// range, not by value.

import { readFileSync } from 'node:fs';

const source = readFileSync(new URL('../src/UI/Login/GoogleSignIn.cpp', import.meta.url), 'utf8');
const start = source.indexOf('constexpr wchar_t kEmailTypeScript[]');
// The declaration ends at the blank line after its last literal. Slicing to
// the first ';' would stop inside the JavaScript itself, which is full of them.
const end = source.indexOf('\n\n', start);
if (start < 0 || end < 0) {
    console.error('the typing script could not be located in GoogleSignIn.cpp');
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

const script = literals(source.slice(start, end));
if (!script.includes('SYLPHE_EMAIL')) {
    console.error('the typing script no longer reads SYLPHE_EMAIL');
    process.exit(1);
}
if (script.includes('submit()') || script.includes('click(')) {
    console.error('the typing script must not submit; Next is the user\'s press');
    process.exit(1);
}

/// Runs the extracted script against a fake identifier page and a virtual
/// clock. Returns the script's answer, the field value and every keystroke
/// with the virtual time it happened at.
function run(email, options = {}) {
    const field = {
        value: options.prefilled ?? '',
        focus() {},
        setSelectionRange() {},
        dispatchEvent() {},
    };
    let now = 0;
    const timers = [];
    const keystrokes = [];
    const document = {
        querySelector(selector) {
            if (options.noInput) {
                return null;
            }
            if (
                selector === 'input[type=email]' ||
                selector === 'input[name=identifier]' ||
                selector === 'input[type=text]'
            ) {
                return field;
            }
            return null;
        },
        execCommand(command, _ui, ch) {
            if (options.execCommandFails) {
                return false;
            }
            if (command !== 'insertText') {
                return false;
            }
            field.value += ch;
            keystrokes.push({ at: now, ch });
            return true;
        },
    };
    const setTimeoutStub = (fn, delay) => {
        timers.push({ at: now + delay, fn });
    };
    // new Function keeps the extracted text out of this file's scope, exactly
    // like ExecuteScript evaluates it inside the page.
    const answer = new Function(
        'document',
        'setTimeout',
        'SYLPHE_EMAIL',
        `return (${script})`,
    )(document, setTimeoutStub, email);

    // Drain the virtual clock. The fallback path records nothing through
    // execCommand, so the field value is the assertion there.
    let guard = 0;
    while (timers.length > 0 && guard++ < 10000) {
        timers.sort((a, b) => a.at - b.at);
        const next = timers.shift();
        now = next.at;
        next.fn();
    }
    return { answer, field, keystrokes, now };
}

const failures = [];
const expect = (label, condition, detail) => {
    if (!condition) {
        failures.push(`${label}${detail ? `: ${detail}` : ''}`);
    }
};

// 1. The ordered walk: every character, in order, with the captured pacing.
const email = 'silent.otter38@example.com';
let result = run(email);
expect('answer', result.answer === 'typing', `got ${result.answer}`);
expect('value typed', result.field.value === email, `got "${result.field.value}"`);
expect('keystroke count', result.keystrokes.length === email.length);
let previousAt = 0;
let previousChar = '';
for (const stroke of result.keystrokes) {
    const gap = stroke.at - previousAt;
    // First pause is the page-settle delay (250..600 ms); the rest are the
    // per-character pause (35..129), with 120..299 added after '@' and '.'.
    if (previousAt === 0) {
        expect('initial pause', gap >= 250 && gap <= 600, `${gap}ms`);
    } else if (previousChar === '@' || previousChar === '.') {
        expect('word pause', gap >= 155 && gap <= 429, `${gap}ms after '${previousChar}'`);
    } else {
        expect('character pause', gap >= 35 && gap <= 129, `${gap}ms`);
    }
    previousAt = stroke.at;
    previousChar = stroke.ch;
}
// Characters arrive in order (keystrokes were recorded as they were inserted).
expect('order', result.keystrokes.map((k) => k.ch).join('') === email);

// 2. A field that already holds text is the user's: nothing typed, and the
//    answer says so.
result = run(email, { prefilled: 'someone@else.com' });
expect('filled answer', result.answer === 'filled', `got ${result.answer}`);
expect('filled untouched', result.field.value === 'someone@else.com');
expect('filled typed nothing', result.keystrokes.length === 0);

// 3. No field on the page (password page, chooser, markup drift).
result = run(email, { noInput: true });
expect('noinput answer', result.answer === 'noinput', `got ${result.answer}`);
expect('noinput typed nothing', result.keystrokes.length === 0);

// 4. `execCommand` refusing is survivable: the value fallback still produces
//    the whole address.
result = run(email, { execCommandFails: true });
expect('fallback answer', result.answer === 'typing', `got ${result.answer}`);
expect('fallback value', result.field.value === email, `got "${result.field.value}"`);

// 5. The script never presses Next: no click or submit calls at all.
expect('no submit in script', !script.includes('submit()'));
expect('no click in script', !script.includes('click('));

if (failures.length > 0) {
    for (const failure of failures) {
        console.error(`FAIL ${failure}`);
    }
    process.exit(1);
}
console.log('ok: order, pacing ranges, prefilled, noinput, fallback, no submit');
