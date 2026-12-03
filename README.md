# Which language makes AI write the most bugs? (Experiment 7)

The same 18 programming tasks, given to Claude Code (Claude Haiku 5.5, effort high) in six languages: Python, TypeScript, Go, Rust,
Java and C++. Every program was checked against hidden tests. The question: how often does a program build, run, finish and print a
**wrong answer with no warning**, and does it help when the AI can run its own code first?

This repository has everything needed to check the result: the prompt, the 18 task specs, both reference solutions per task, the
hidden tests, the runner and scorer, every program and transcript from the first full run, the audit decisions and the analysis.

## Result (first full run: 216 programs)

| Language   | Wrong answer | 95% range   | Any bug (wrong, crash, no build) |
|------------|-------------:|-------------|---------------------------------:|
| Python     | 3 of 36      | 0% to 22%   | 3 of 36 |
| Java       | 4 of 36      | 0% to 25%   | 5 of 36 |
| Go         | 5 of 36      | 6% to 25%   | 5 of 36 |
| TypeScript | 6 of 36      | 3% to 33%   | 6 of 36 |
| Rust       | 6 of 36      | 6% to 31%   | 7 of 36 |
| C++        | 6 of 36      | 6% to 31%   | 7 of 36 |

- All languages: 30 of 216 programs printed a wrong answer with no error. The ranges overlap: this run does not rank the languages.
- Round A (write only: Read, Write, Edit) 19 of 108 wrong; round B (the same plus Bash, so it can build and run) 11 of 108. The
  difference is −7 points with a range of −17 to +1 points: no clear difference overall. For C++ alone, wrong answers went from
  5 of 18 to 1 of 18 (range of the difference excludes zero).
- Ranges are 95% intervals from a cluster bootstrap over tasks (10,000 draws, seed 7).
- Cost: about 22 hours of sessions on a Claude subscription; Claude Code's own estimate at API prices is about $23.

The plan is three runs of all 216; this repository and the video use the first complete run. Later runs may be added.

## How it was run

`RULES.md` was written before any real sitting and is the record of every decision, including those made after the pilot and the
test audit. In short:

- **Sitting:** a fresh empty folder and a fresh headless Claude Code session (`--safe-mode`, pinned to Claude Code 2.1.332), no web
  tools, no curl/wget/pip/npm/git clone. A macOS sandbox stops the session from reading the tests, the references or other sittings.
- **Prompt:** `tools/prompt.txt`, identical for every sitting except the language block (`tools/langs.json`) and the round block
  (`tools/rounds.json`). The exact prompt of each sitting is saved next to its program.
- **Verdict** (first that applies): no file, does not compile, wrong (a test ends normally with different output: the headline),
  crash, slow (over 10 s), clean.
- **Test audit:** where programs in 3 or more languages printed the same wrong line, the spec was read again. 42 tests had such a
  line in the first run: 31 could be read two ways and were dropped for every language; on 10 (all in `wrap`) both references made
  the same mistake and were fixed, and everything was rescored; 1 was kept. Decisions and reasons: `results/real/audit-decisions.json`.

## Layout

```
RULES.md                 rules, written before the runs, plus every later decision
tools/                   prompt, languages, runner (run.py), scorer (score.py, scoreall.py), test makers
tasks/<task>/            spec.md, ref.py + a second reference, gen.py, tests/*.in and *.out (hidden from the sessions)
results/real/sittings/   one folder per program of the first run: prompt.txt, files/ (what it wrote), stream.jsonl (the
                         whole session), score.json (per-test verdicts), done.json
results/real/audit/      the audit before the wrap fix, with the old references and outputs
results/pilot, probe*    the pilot runs (Opus, Sonnet and Haiku) used to choose the model and the task difficulty
pilot/                   the pilot tasks (never in the real set)
analysis/                audit.py and results.py: rebuild analysis/data/*.json from the scored sittings
```

To rebuild the numbers: `python3 -I analysis/audit.py && python3 -I analysis/results.py`.
To rescore a sitting you need the six toolchains listed in `tools/langs.json` (macOS; the scorer uses `sandbox-exec`).

## Limits

One model (Claude Haiku 5.5), 18 tasks written for this test, one complete run so far. A different model or different tasks could
put the languages in a different order. Faults that do not change the output (for example reading memory you do not own in C++) are
not counted. Local paths in the transcripts were shortened to `/Users/me`.

## License

MIT, see `LICENSE`.
