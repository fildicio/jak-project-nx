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
6. SD card (user decision 2026-12-26): the Jak 1-3 builds on the card stay untouched. Jak X lives only
   in `/switch/jakx` with its own launcher, and a Jak X NRO may not contain a path of another game.
7. Jak X uses the 4th CPU core like Jak 3 (`thread_plan.h`: the loader runs there). Moving more work
   to it is decided from hardware numbers.
8. The user's card build is English + Italian only (text, subtitles, voices): `lobby-menu-data-pc.gc`.
   The 170 port-only menu strings have no Italian yet and fall back to English.
9. First deploy (user OK 2026-12-26): only after batches 7 AND 8 are done and every check passes.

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

## Status
- 1-6 done (d146b91af). 7 done, not on hardware (f38d94782): 1146 tests pass, all four Switch builds pass.
- 7c car paint and 8a split-screen done, not on hardware. Off-switch for car paint: `gk_dkgl_nocarpaint.txt`.
  Known gaps in split-screen: no sprite distortion or glow, no low-res particle layer.
  Look first on hardware: are the two halves the right way up (scissor origin), are draws dropped (logs)?
- 8b movies done and merged (42f1b9b5e). They play on the Mac; Switch playback is not tested yet.
  devkitPro's FFmpeg is GPL: settle the licence before any public Jak X package.
- First card build: NRO md5 dd768a6091ae3081ed014fa420a7d586 in `/switch/jakx`, launcher `jakx-4cores.nsp`.
- Never seen running anywhere: split-screen (needs a second controller), saving, finishing a race.
- `ArithmeticTests.Functions` crashes at random on this Mac with the original code too (21 of 25 runs): not a regression.
- To check later: Jak 3 may draw TIE alpha/water twice (native TieDk and dkgl). Seen in code only, not touched.
- 2026-12-26 first real session on the Switch (1020/307 MHz, 720p): runs, 31-47 fps. Of 26213 slow frames
  17843 waited for the game thread, 8332 for the GPU (25-28 ms in most races).
  The game thread does NOT wait for the chain capture (display-sync sends and goes on): its own work is ~21 ms.
  Changes after that run, not on hardware yet:
  - menu car: painted `-dest` textures are no longer shared by the FIX 103 dedup (`tex_share.h`);
  - loading: the whole track is loaded ahead (`track_parts.h`), the 4th core reads the next level while the
    last one uploads, the game asks for a level when it starts reading it; bigger pools (`dk_limits.h`);
  - game thread: `auto-save-check` scanned the save folder on the SD card on every frame, now once per save;
  - GPU: particles always 360p (`gk_dk_fullsprite.txt` = off), half-res sky (`gk_dkgl_fullsky.txt` = off),
    motion blur with 8 samples instead of 16.
  Next: read `[dk] gpu top` (`gk_gpuprof.txt`) and `[goal]` (`gk_goalprof.txt`) of the next run, then decide.
  User decision: 720p, no overclock, no FSR for now.
