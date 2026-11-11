# Phase 2: Bisect the xollvm crash on Bot.cpp / UIManager.cpp

Continuation of `MIGRATION-xollvm-release.md` on branch `feat/xollvm-release-toolchain` (current: commit 6286d9e). Same safety rules from Section 0 of that file still apply in full — in particular: do not sign, do not touch `Release`/MSVC, do not force a pass combination past a crash by trial-and-error forever. This phase has a hard stop condition (Section 4).

Observed fact to build on: the crash happens with `mba/bcf/flattening/strenc` — **`vm` was not even used**. Don't jump to trying `vm` next; isolate within the pass set that's already crashing first.

---

## 0. Fix `UIManager.cpp` scope first — this one doesn't need bisection

`UIManager.cpp` was misclassified. Per the original Step 1 classification rule (UI/hot-path code stays unobfuscated), it should never have had CFG-altering passes in the first place. The only thing worth protecting there is literal text (feature/menu names), which `strenc` alone handles with no control-flow risk.

**Action:** change every annotation in `UIManager.cpp` to `strenc` only (drop `mba`, `bcf`, `flattening` from this file entirely). Rebuild just this file's target. If it no longer crashes, done for this file — move on to Bot.cpp. If `strenc` alone *still* crashes, treat it the same as Bot.cpp below (go to Section 1).

## 1. Bisect Bot.cpp: find the exact crashing pass

Do this function-by-function, not file-by-file — `Bot.cpp` likely has both small and large functions, and only the large/complex ones (long switch statements, deep nesting — typical of automation state machines) are likely to trip the bug.

1. Temporarily strip annotations from **all but one** function in `Bot.cpp`, rebuild. Confirm the file compiles clean with zero annotated functions (sanity baseline).
2. Re-add annotations one function at a time, in order from *shortest to longest* (by line count or cyclomatic complexity if you can get it from a linter). Rebuild after each addition.
3. The moment a rebuild crashes, you've found the specific function. Record its name, line count, and rough structure (loop count, switch-case count, early-return count) in `MIGRATION-REPORT.md`.
4. On that one function, bisect the **pass list** itself: try `strenc` alone → `strenc+mba` → `strenc+mba+bcf` → `strenc+mba+bcf+flattening`. Add one pass at a time, rebuild each time, until you reproduce the crash. This tells you exactly which single pass is incompatible with this function.

## 2. Once the crashing pass is identified

- **If it's `flattening`:** drop `flattening` for that function (and any other function with similarly large switch/loop structure), keep `mba+bcf+strenc`. Flattening is the pass most commonly reported to choke on large basic-block counts in OLLVM-family forks — this is the most likely culprit.
- **If it's `bcf`:** same approach, drop `bcf` only for that function, keep `mba+flattening+strenc`.
- **If it's `mba`:** less common to crash, but if confirmed, drop it only for that function.
- **If dropping one pass still isn't enough** (function crashes even with just `mba` or just `bcf` alone): this function likely needs to stay **unobfuscated** or **manually split into smaller helper functions first** (refactor), then re-annotate the smaller pieces individually. Don't force it — an unobfuscated function that works beats a crashed build.

Apply the same bisection to any other function in `Bot.cpp` that was annotated, not just the first one that crashes — there may be more than one.

## 3. Rebuild, retest, remeasure

After adjusting annotations:
1. Full `ReleaseXollvm` build — must succeed with zero crashes across every file in the sensitive set.
2. Full 6-suite test run again (GameTests, UITests, ProtocolTests, SmokeTests, CoreTests, LicenseTests) — must stay at 0 failed, same as before.
3. Re-run the leak measurement (same tool/method used for the 111 / 96 / 111 numbers already reported). Record the new number.

## 4. Stop condition — when to stop iterating and just report

- If after bisection the leak count is meaningfully below the MSVC baseline (report's own target: **< 40 feature strings**) with all tests green → proceed to Step 9 of the original plan (signing), still gated on `ARVC_PFX_PASSWORD` being available in the session.
- If you've bisected every annotated function in `Bot.cpp` and `UIManager.cpp` and the best achievable leak count is still not meaningfully improved (i.e. most of the sensitive functions simply cannot take any CFG pass without crashing, even individually split) → **stop, don't keep retrying pass permutations indefinitely.** Write a clear summary to `MIGRATION-REPORT.md`:
  - Which specific functions cannot be obfuscated with the current xollvm build and why (exact pass + crash signature for each).
  - The best leak number actually achieved.
  - A recommendation: either (a) file a minimal reproducer issue against `und3ath/xollvm` on GitHub with the specific function's structure (strip to a synthetic function with the same shape — big switch, N branches — don't paste proprietary bot logic into a public issue), and wait on an upstream fix, or (b) accept partial protection (strenc everywhere + CFG passes only on the functions that tolerate them) as the interim shipped state, clearly documented as such — not a final GO without a human decision on which trade-off to accept.

Do not sign or ship anything from this phase without that explicit human decision if the stop condition in this section is hit.
