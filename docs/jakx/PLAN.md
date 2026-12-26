# Jak X on Switch: port plan (AI-assisted)

Branch `jakx-port`, worktree `SWITCH/jak-project-jakx`. The main folder stays on `deko3d-migration`.
Roles: Claude Opus = architect, reviewer, tester. Sonnet 5.6 = coder. Qwen is not used.

## Source
- Upstream: `open-goal/jak-project` master `071e41f29` (v0.4.2 + #4525).
- 3-way merge base: `427c95255`. Do not use a later base: it silently drops upstream changes.

## Hard rules
1. Jak 1, 2 and 3 must behave exactly as before. A shared change is either
   (a) only active for `GameVersion::JakX`, or (b) proven identical for the others by a test.
2. Never drop a Switch fix (`__SWITCH__`, `FIX nnn`, deko3d hooks) when resolving a conflict: keep
   ours, then add the Jak X part.
3. Every new piece of code gets a gtest in `test/` that fails without the change.
4. No new native deko3d renderer. New effects go through dkgl.
5. No commit without the reviewer's test run. Nothing goes to the SD card without the user's OK.

## Skipped on purpose
- FR3 format change (Hfrag buckets, #4494): keeps our FR3 v44, so Jak 1-3 need no re-extract.
- Upstream loader rework: we have our own loader. Only `get_merc_model(name, level)` is needed.
- `kmalloc` restructure, `GameLaunchOptions` port default and `klisten` changes for Jak 1-3.
- Jak 1/2/3 goal_src and config, SDL update, docs, CI, removal of `-nosound`.

## Batches (each ends with build + full tests + comparison with the baseline)
| # | Content | Extra test |
|---|---|---|
| 0 | Baseline of the untouched branch | full `goalc-test` result saved |
| 1 | Jak X-only data: `goal_src/jakx`, `decompiler/config/jakx`, reference files | diff vs upstream is empty |
| 2 | Decompiler and extractor | FR3 of Jak 1-3 byte-identical; decompiler tests |
| 3 | Compiler (`goalc`, type system) | Jak 1-3 ARM64 objects byte-identical |
| 4 | Kernel, overlord, sound, mips2c, runtime | per-game RPC, kmalloc and port tests |
| 5 | OpenGL renderer: Jak X buckets, sky, movie, car textures | replay goldens unchanged |
| 6 | Jak X runs on the Mac (needs the ISO) | boot, menu, one race |
| 7 | Switch build, scripts, native bucket tables, dkgl additions | bucket-table tests, `check-switch.sh` x3 |
| 8 | Split-screen, then movies (FFmpeg) | scissor and viewport tests |
