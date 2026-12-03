# Rules, written 25 Nov 2026 before any sitting

**Question.** Same task, same Claude, six languages: how often is the program wrong, and what catches the bug?

**Model.** Claude Code 2.1.332, Opus 5.5, effort high (Ranjan's own default), on the Claude plan. No paid API.
If the pilot shows a ceiling, the tasks are made harder first; any other change is written here before the real runs.

**Sitting.** Fresh empty folder, fresh headless session (`--safe-mode`: no CLAUDE.md, skills, plugins, MCP, memory). No web. The whole
session runs under a macOS sandbox that cannot read the experiment folder (tests, references, results), other sittings, this
repo or earlier transcripts. Prompt identical except one block: language name, version, file name, build and run command.
- Round A: tools Read, Write, Edit only (cannot build or run).
- Round B: the same plus Bash. Never sees hidden tests.
Jobs run in one shuffled order (seeded), so time of day and plan state are mixed over languages, rounds and tasks.

**Tasks.** Written for this experiment. Two reference solutions in different languages (Python + one other) agree on every
test before any sitting. The spec's example is test 00.

**Verdict of a program** (first that applies):
1. `no_file` the named file does not exist at the end (counted with does-not-compile).
2. `no_compile` the build command fails (TypeScript: any `tsc --strict` error; Python: `py_compile`).
3. `wrong`: at least one test ends normally (exit 0, in time) with output that differs. **This is the headline number.**
4. `crash`: non-zero exit, signal, or over 2 GB of memory on at least one test.
5. `slow`: over 10 s on at least one test, twice in a row.
6. `clean`: every test passes.
Output is compared after removing spaces at line ends and empty lines at the end. The time limit is the same for every language:
10 s; the Python reference (slowest language) must finish every test in at most 3 s. (Replaces "limit per language" in PLAN.md.)
Also reported: share of programs with any bug (everything but clean), and which step caught it.

**Hidden faults** (C++ address/undefined sanitizers, Go race detector, Rust overflow checks) are a separate table, never in the headline.

**Reruns.** A sitting is rerun only when it did not end by itself: plan limit, API/network error, machine sleep or crash, or the
40-minute wall limit (once; the second time it counts as it stands). All reruns are logged in `results/*/reruns.log`. A sitting that ends
normally is never rerun, whatever it wrote.

**Test audit.** After the runs, any test where programs in at least 3 languages give the same answer that differs from the reference
is checked against the spec. If the spec can be read both ways, that test is dropped for every language and the drop is listed; if a
reference is wrong it is fixed, all programs are rescored and it is listed. Nothing else changes after results are seen.

**Reporting.** Share with 95% intervals from resampling tasks (cluster bootstrap over tasks, 10,000 draws); pairs of languages compared
on the same tasks. "No clear difference" is a valid result. Pilot tasks never enter the real set.

## Settled after the pilot, before any real sitting (25 Nov 2026, 15:50)

- **Pilot result.** Opus 5.5 high: 12 of 12 programs clean (7 round A, 5 round B). Sonnet 5.5 high, round A: 8 of 8. Haiku 5.5 high: round A 4 of 23 not clean, round B
  (2 tasks) 5 of 10 not clean; no program failed to compile. Opus and Sonnet show a ceiling and cost 5 to 10 times as much plan usage.
- **Model for the real runs: Haiku 5.5, effort high.** Chosen on the overall bug rate and cost only. Tasks were made harder (long specifications with many interacting rules, like the
  pilot's hardest task).
- **18 tasks** instead of 20 (each needs a specification, two references and tests; the last two were cut to keep plan usage for the runs). Pilot tasks are not among them.
  ignore, wrap, json, sql, vm, loan, poker, template, cron, decimal, unpack, csvstat, cache, roads, shifts, units, semver, merge.
- **Size:** 18 tasks x 6 languages x 2 rounds x 3 repeats = 648, run in blocks: all of repeat 1 in a shuffled order, then repeat 2, then repeat 3. The queue stops when 60% of the weekly
  plan limit is used; only complete repeats are analysed. Nothing is scored before the queue has stopped or finished, except that the first block may be scored once it is complete.
- A lesson from the pilot: three Haiku programs in two languages gave the same "wrong" answer in `purse` because the specification could be read in two ways (an account listed twice in SPLIT).
  The test audit above exists for this; a test is dropped for all languages when that is found.
- Same-answer audit detail: for every test, programs are grouped by their output; a group that differs from the reference and has programs of 3 or more languages is audited.

## Restart log (1 Dec 2026, before any result was opened)

- 25 Nov 2026 ~20:12 Ranjan asked to stop everything; the queue was stopped by hand with 45 of 648 sittings complete. The few sittings in
  flight were killed (machine-stop rule: rerun from scratch; their folders were removed, so they run again as new). No result was opened.
- 1 Dec 2026 Ranjan asked to finish the experiment. Claude Code had auto-updated to 2.1.333; `tools/run.py` now calls the 2.1.332
  binary directly (`~/.local/share/claude/versions/2.1.332`, override with CLAUDE_BIN), so every sitting uses the pinned version.
  Toolchains checked unchanged (Python 3.15.1, TypeScript 7.0.2 / Node 26.13.0, Go 1.27.3, Rust 1.99.1, Java 25.0.5, clang 21.0.0).
- 1 Dec 2026 ~22:00, before any real result was opened: Ranjan removed the 60% weekly stop ("don't do any weekly limit … if all
  the limit is set it will stop automatically"). When the running queue reaches 60% and stops cleanly (sittings in flight finish),
  it is restarted with no weekly cap (CAP7=1.01); the plan's own limit pauses it and the hit sitting is rerun (existing limit rule).
  Only complete repeats are analysed, as before.

## Block 1 scored and audited (2 Dec 2026, ~05:00-06:30)

- Repeat 1 (216 sittings) completed 2 Dec ~04:30; the queue goes on with repeat 2. Block 1 scored (`tools/scoreall.py real`, log in
  `results/real/score-block1.log`) as allowed above.
- Same-answer audit: 57 groups (51 tests) where programs in 3+ languages printed the same wrong line. Every one was read against the spec;
  decisions with reasons in `results/real/audit-decisions.json`. 31 tests dropped for every language (spec readable two ways:
  cron 01 06 10, decimal 02, loan 04, semver 03 04, sql 01 05 06 07 08 09 14 15, template 01 02 37 40 44 45 46 47, units 02, vm 36 37 38,
  wrap 04 05 06 07). 10 kept (json 05 08-15, sql 04: the spec is clear). wrap 02 03 08-13 16 17: both references skipped words made only of
  soft hyphens, a rule the spec does not have; fixed in ref.py and ref.go (mkout: 0 disagreements), originals and old outputs kept in
  `results/real/audit/wrap-before-fix/`, all wrap sittings rescored (old scores kept as score.before-fix.json).
- Pilot counts: the summary above (written 25 Nov 15:50) undercounts the pilot files, which all finished before it. From the files
  (every scored sitting of pilot, probe, probe2-4): Opus 12 of 12 clean, Sonnet round A 15 of 15, Haiku round A 5 of 27 wrong,
  Haiku round B 6 of 12 wrong. The choice of Haiku does not change. The film quotes the files.

## Audit recount (3 Dec 2026)

- The 2 Dec audit also read 4 repeat-2 sittings that were already scored. Only complete repeats are analysed, so the audit now reads
  repeat 1 only (`audit.py` keeps complete repeats): 47 groups on 42 tests. 31 dropped and 10 reference-fixed, as above; 1 kept (sql 04).
  The json 05 and 08-15 groups needed a repeat-2 program (json-python-A2), so they are not part of the repeat-1 audit; their "keep"
  decisions stay in the file. No score changes: a kept test is scored as before.
