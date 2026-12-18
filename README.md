# Archive: local CUzeBox copies, 2026-12-18

Snapshot of every emulator copy found on the development machine during
the consolidation into `main`, so that no experiment is lost even though
it was not merged.

- `diffs/<copy>/`: per-file unified diffs of each post-October copy
  against the closest commit in this repository (named in `index.md`),
  plus any files that copy added (`new__*`). Unchanged files are omitted.
- `forks/<fork>/`: full source text of forks that predate this
  repository (no ROMs, save states, user configs or build outputs).
- `reports/`: the audit of what each copy contains, classified as
  merged into main, already in main, or test/game-specific hacks.

Everything classified as a real feature or fix was merged into `main`
through the consolidation pull request. Items left here are game-specific
test hooks (NET_PROBE, PRAGE_*, WORLD1_AUDIT, ...), experiments
(raw-pad, Uzem .cap capture, UART overrun bench, TLS-verify gate) and
older versions of code main has since rewritten.
