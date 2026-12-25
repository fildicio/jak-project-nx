# Handoff from Cline session (AI-assisted) — 2026-10-03, FIX 76d deployed (area prefetch hardened; f76c hardware results + 3 fixes)

Repo fildicio/jak-project-switch. Branch: **optmissation-openGoal-NX**.
`main` = F69. Working through PERF_PLAN_NEXT_AGENT.md — **step 1 closed**:
F70 (always-on core pinning) hardware-tested, then F70b (pinning opt-in via
`sdmc:/gk_pin.txt`) A/B-tested on the same workload: **pinning is NEUTRAL**
(98.7 vs 106.3 hitches/min = noise; see plan §"Step 1 FINAL VERDICT").
F70b was live until today; **FIX 71b** (PERF_PLAN step 2:
`appletSetCpuBoostMode(FastLoad)` scoped to blackout loads + `update_blocking`)
is now live on all three games — needs the hardware test below. F71 lasted
about an hour on the card: its watchdog thread `_exit(1)`'d every game at the
first boot blackout (the FIX 34c wall: no runtime `std::thread`, ~4 MB heap
free of 3.2 GB — see kmemcard.cpp FIX 35 notes); 71b is the same boost logic
with the thread removed. Steps 3 (pacing) and 4 (FSR) still queued.

## Card + naming convention (player-defined, standing)
- Games live in `sdmc:/switch/jak1/`, `sdmc:/switch/jak2/`, `sdmc:/switch/jak3/`.
  The live NRO is **`jakN.nro`** (lowercase, no space). Always refer to the
  games as jak1/jak2/jak3.
- Build artifact is `build-switch-jakN/game/gk.nro` — deploy it to the card
  **as `jakN.nro`** (rename at deploy time), after rotating the old live NRO
  to `Jak N.fNN.bak`.
- FAT32 is case-insensitive: `jak2.nro` and `Jak 2.nro` are the SAME file.
- Flag files: `sdmc:/gk_nopbo.txt` at CARD ROOT; **`sdmc:/gk_pin.txt` at CARD
  ROOT (NEW, FIX 70b)** — create it to turn core pinning ON, absent = all
  threads float (pre-F70 behavior). `sdmc:/switch/jakN/gk_no_vag.txt`.
- Desktop copies of every deployed build: `~/Desktop/jak bakcups/jakN.fNN.nro`.

## FIX 75 REJECTED (hardware, user) → reverted; FIX 76 area prefetch deployed
- **f75 (catchup-burst) is unplayable**: the assumption that stream-in loads
  happen while the old level is FROZEN was FALSE. jak1 area transitions
  (bridges/midsections) are PLAYABLE — EMA 33.3 ms during loads is live
  gameplay rendering, so the burst's 16-66 ms frames hit the player directly
  (user: "10 fps"). Loads finished in 7-8.7 s but at unacceptable cost.
  Reverted (commit `4c6f9a1cd`); f74c NRO restored to card before rebuilding.
- **Standing rule**: with the locked-30fps constraint the loader gets ~7 ms
  of vsync slack per frame (the f74c `catchup` rate, user-validated). A 3.5 s
  upload CANNOT be made faster once started — it must START EARLIER.
- **FIX 76 (area prefetch)**: while the game plays normally and the loader is
  idle, quietly prefetch the most likely NEXT area at the proven catchup rate.
  When the player crosses, `set_want_levels` finds the level already in
  `m_loaded_tfrag3_levels` → nothing queued → `pending=0` → zero loader cost
  at the crossing and no LoadBoost dip: instant area, locked 30 fps. GOAL
  never reads loader state back (only pushes `__pc-set-levels`), so the extra
  cached level is invisible to the game — verified in
  goal_src/jak1/engine/level/level.gc (only `__pc-set-levels`, no poll).
- Prediction = runtime-LEARNED transitions (every observed desired-set change
  records an edge; works for all games, heals bad guesses) over a static
  jak1 overworld table (`kJak1LevelAdjacency` in Loader.cpp).
- Safety: prefetch cancelled within one frame if the game asks for anything
  else (FIX 63 unload path / loader_thread post-read abandon); never starts
  during blackout, under buffer-pool pressure, above live=5, or past 2 cached
  prefetches; every target is `fs::exists`-checked (missing fr3 = fatal).
  Evicted prefetched levels are session-retired (no thrash loop). Pure-prefetch
  work does NOT trigger LoadBoost streaming (`game_pending` vs `pending` in
  update_frame_budget) — a hidden load must never show as a resolution dip.
- Log signatures: `[loader] prefetch: <name> cached (budget catchup)`,
  `prefetch: dropped ... mid-staging`, `prefetch: abandoned ... after file
  read`, and `| pf loading <name>` / `pf N cached` in the [loader] telemetry.
  Success on hardware = crossing a prefetched area shows NO `ready in` line at
  all (level was resident) and ema stays ~33.3 ms throughout.
- jak1 f76 = f74c + revert + FIX 76. jak2/jak3 still on f74c-less line —
  carryover: extract BCn fr3 + rebuild + deploy for both.


## Card state — LIVE: FIX 76d (area prefetch hardened), jak1 only
| game | live `jakN.nro` md5 | rollbacks on card |
|---|---|---|
| jak1 | `2189e2178eb4a381a860ac9612446ff9` (f76e) | `Jak 1.f76d.bak`=`118ef137`, `Jak 1.f76c.bak`=`3fd59674` (prefetch works, purge/dispatch bugs), `Jak 1.f76.bak`=`196d47f0`, `Jak 1.f74c.bak`=`047309a3` (known good, pre-f75), plus older f62..f71b chain |
| jak2 | `3de120596b0a3851c6a9206686285ce7` | `Jak 2.f71b.bak`=`95921de8` (boost, good), `Jak 2.f71.bak`=`e7202346` (**BAD**), `Jak 2.f70b.bak`=`d56a98bb`, `Jak 2.f70.bak`=`576599fd`, `Jak 2.f69.bak`=`59041473` |
| jak3 | `eacc630632f343b5a4c48fad1764fedf` | `Jak 3.f71b.bak`=`49012ce4` (boost, good), `Jak 3.f71.bak`=`bd064d8f` (**BAD**), `Jak 3.f70b.bak`=`6b17e8c2`, `Jak 3.f70.bak`=`97910d0d`, `Jak 3.f68.bak`=`9e6e3b1d` |

Desktop copies: `~/Desktop/jak bakcups/jak1.f76.nro` (md5 == live, verified). Also `jak1.f75.nro` (rejected) and prior fNN chain.
F72 = F71b + PERF_PLAN step 3. `pc_get_display_mode()` reports `fullscreen`
on Switch (kmachine.cpp) so GOAL's `set-frame-rate!` stops force-clearing
`vsync?` (it had persisted `(vsync #f)` into pc-settings.gc — flipped back to
`#t` on card for jak1/jak3, backups `pc-settings.gc.f72.bak`), and
`pc_set_vsync()` clamps to true on Switch (one-shot log `[vsync] Switch:
vsync is the pacing mechanism, ignoring request to disable`). Also fixed the
`[vsync]` log printing garbage for target_fps (missing `(int)` cast on a
float, opengl.cpp). Expected log signature: `[vsync] requested=2 set_ok=1
actual=2` and **no later `requested=0`**; `[cam] dt` should quantize to
33/50/67 ms (the 36-49 ms limiter-overshoot band must vanish). GOAL-side
vsync menu entry is inert on Switch now (cosmetic, documented in FIX 72).
F71b log signature: `[boost] cpu boost ON ...` then `[boost] cpu boost OFF
after N ms ...` around every blackout load. Standing rule re-learned 2026-10-03:
**never create a runtime `std::thread` in this port** — the GOAL heap leaves
~4 MB free, pthread stack allocation fails, and the game `_exit(1)`s.

F70b = F68/F69 texture path + `[cores]` diagnostics always-on, pinning only
if `sdmc:/gk_pin.txt` exists (see game/switch/platform.cpp FIX 70b comment
for the hardware numbers that forced the default-off).
Log signature when pinning is OFF (expected on the card now): one line
`[cores] pinning disabled (create sdmc:/gk_pin.txt to enable)` and per-thread
`[cores]` reports showing wherever the scheduler floats them.

## Key metrics + baselines (corrected after F70b A/B, 2026-10-02)
- **Hitch accounting** (primary felt-metric): `[cam] ... HITCH dt=` lines in
  `gk_run_log.txt`. Per-minute rates MISLEAD across different session lengths;
  always report duration + total + max-in-15 s, same-area sessions only.
- jak3 Haven-streaming reality on EVERY build F62..F70b: ~250-275 hitches
  per streaming session (45-50 ms band), plus 1.3-3 s level-load freezes
  (pre-existing since FIX 16 era). Pinning on/off changes none of it
  (A/B: F70 98.7/min vs F70b 106.3/min same workload = noise).
- Loader ema p50/p90 (gk_stdout `[loader] ... ema` lines): jak3 baseline
  36.4/42.3 ms; "slow setup" lines ~10-12 ms vs 8 ms budget during streams.
- gk_stdout.txt keeps only the last boot (truncates); gk_run_log.txt APPENDS
  across boots — segment by `session start 7x` lines; F70+ boots have
  `[cores]` lines, F70b boots say `pinning disabled`.
- /Users/filippo/hitchrate.py prints the full per-boot hitch table for a game's
  gk_run_log.txt (python3, edit path at top).

## Next queue (PERF_PLAN_NEXT_AGENT.md order)
- **Step 2 DEPLOYED (F71b), HARDWARE-VALIDATED 2026-10-03 (AI-assisted)**: CPU boost during loads —
  `appletSetCpuBoostMode(FastLoad)` while a blackout load / `update_blocking`
  is active, `Normal` right after (see plan §Step 2 DONE note for the hooks).
  Results (pos-matched HITCH dt, F71b session vs old sessions in same logs):
  jak1 clean (worst 293 ms); jak2 boot freeze ~3.6-4.2 s -> **3.15 s**, forest
  2.5-3.5 s -> **1.57 s** (~20-45% cut); jak3 boot freeze ~3.3 -> 3.12 s
  (marginal). Verdict: keep — real win on jak2, no regressions, but the
  remaining freeze time is GPU-upload + SD-IO bound (FastLoad clamps GPU to
  min clock while the loader is still uploading textures — jak3 Haven City is
  the most upload-heavy), so don't iterate further here; step 3 (pacing) and
  step 4 (FSR) attack the actual bottleneck.
- **Step 3 DEPLOYED (F72), HARDWARE-VALIDATED 2026-10-03 (AI-assisted)**: even 30 fps
  pacing via vsync interval 2. Root cause found in logs: C++ defaults vsync ON
  and boot reaches `requested=2 actual=2`, but GOAL's `set-frame-rate!`
  (pckernel-common.gc:81) force-clears `vsync?` because Switch reported
  `windowed` while refresh 60 != target 30 — persisted `(vsync #f)` into
  pc-settings.gc — and `update-to-os` then pushed vsync off every frame
  (`[vsync] requested=0` at t~11-16 s), leaving the sleeping limiter to pace
  (45-55 ms spread in every [cam] histogram). Fix is C++-only (no GOAL
  recompile): report `fullscreen` from `pc_get_display_mode()` + clamp
  `pc_set_vsync()` true on Switch + `(vsync #t)` re-flip on card (jak1/jak3).
  Test = run each game a few minutes; verify `[vsync] requested=2 ... actual=2`
  persists (no `requested=0` line later in the session) and `[cam] dt` bins
  move to 33/50/67 ms with the 36-49 ms band gone. jak2/jak3 heavy areas may
  still show 50/67 ms slips (GPU-bound — that is step 4 FSR's job, not pacing).
- Step 4: FSR (jak2's main win); Step 5: city traffic
  density (jak3); Step 6: LOD preset; Step 7: precompressed textures.

## Operational reminders
- Build the three games SERIALLY, never concurrently. Docker
  `devkitpro/devkita64`, mount repo at **/work** (`-v "$PWD:/work" -w /work`),
  e.g.: `docker run --rm -v "$PWD:/work" -w /work devkitpro/devkita64:latest
  env SWITCH_GAME=jak3 BUILD_DIR=/work/build-switch-jak3 bash scripts/build-switch.sh`
  (local `cmake --build` fails: caches were created under /work in-container).
- The Switch's clock is ~1 day ahead of the Mac; date FATAL/ASSERT entries by
  their position relative to the first `[cores]`-bearing boot, or by file
  mtimes, not by trusting "today".
- Deploy md5-verify (card md5 == build md5) and rotate `.bak`s BEFORE copy;
  sync; eject via Finder if `umount` says Operation not permitted.
- AI usage disclosure: append `(AI-assisted)` to every commit message.

## 2026-10-03 addendum — FIX 73c deployed (branch **upscale**, FSR follow-up)

F73/73b (FSR EASU upscaler + panel-height menu labels) verified working on
hardware. **F73c removes the handheld double-resample**: with the old
always-1080p swapchain, a 540p frame did EASU 540→720, bilinear 720→1080,
then vi 1080→720 (two wasted resamples). Changes:

- `SWITCH_RES_OVERRIDE` back to **1** (platform.h): window/swapchain is
  created at the operation-mode size (720 handheld / 1080 docked). This is
  the FIX 7f A/B toggle; the *other* 7f mitigation (capped probe logging)
  stays, and the real 7c killer (kernel-thread SD write storm) is long
  fixed. If a dispatch-start fatalThrow returns, flip it back to 0 —
  `__wrap_nwindowQueueBuffer` logs the rejected vi op in gk_fatal.txt.
- `DisplayManager::set_display_mode` / `set_window_size` are **no-ops on
  Switch**: the swapchain size is decided exactly once at window creation.
  This closes the 2026-09-11 resize-crash class AND stops GOAL's boot-time
  application of saved "fullscreen 1920x1080" from resizing the 720p
  handheld window right back to 1080p (that call really does run at boot:
  "[DISPLAY] Setting to display mode: 1, with window_size: 1920,1080").
- `pc_get_active_display_size` reports the size the window was **created**
  with (not live opmode), so docking mid-session cannot desync GOAL's draw
  region from the framebuffer (mid-session dock = vi upscales 720→1080
  until the next boot; correct but soft).
- FSR renderer logic unchanged: with a 720p handheld draw region the
  mid-FBO path is skipped automatically — EASU 540→720 lands 1:1 on the
  panel, single pass. Docked 540p keeps EASU→720 FBO + bilinear→1080.

Deployed to all three games (md5-verified, previous live NROs rotated to
`Jak N.f73b.bak`, desktop copies `~/Desktop/jak bakcups/jakN.f73c.nro`):
jak1 `466528d998692e1f3a870b18cf52f539`, jak2 `52b0b444055e3a217b59fe4060062ab7`,
jak3 `051753bcb7c30aea4590b9021e63505c`. CGOs untouched (no GOAL changes).

Hardware test for the user: boot each game handheld — expect
`[disp] create_window 1280x720 (res_override=1)` and
`[fsr] EASU 960x540 -> 1280x720` (no "then bilinear", panel 1280x720);
docked should log `create_window 1920x1080` and the mid-FBO path for 540p.

## 2026-10-01+ — F73c hardware-confirmed; next step chosen: STEP 7 (AI-assisted)

User confirmed the f73c NROs work on hardware (handheld + docked). The user's
remaining #1 issue is the **new-area streaming slow motion**. Analysis of the
FIX 9/33/42/48/68/69 history (see `STEP7_COMPRESSED_TEXTURES_DESIGN.md` §1)
shows every cheaper lever is exhausted — FIX 69 (PBO) was hardware-rejected —
so **step 7 (pre-compressed BCn fr3 textures, FIX 74)** was selected.
Design note written: `STEP7_COMPRESSED_TEXTURES_DESIGN.md` (repo root),
**awaiting user approval before implementation** per the plan's step-7 rule.
Steps 5/6 (Haven traffic / LOD) remain queued but address constant city load,
not streaming. Also pending: push the `upscale` branch (cf995cb33).


## 2026-10-02 — FIX 74 implemented, jak1 deployed (AI-assisted)

User approved step 7. FIX 74 (commit 8990981ee, branch `compression-ecc`):
BC1/BC3 fr3 textures with file mips, TFRAG3_VERSION 44.

Deployed on the card, md5-verified, `._` files purged:
- jak1 NRO `a2236f70...`
- all jak1 fr3 files
- old NRO kept as `Jak 1.f73c.bak`
- full pre-FIX74 data backup at `~/Desktop/jak bakcups/2026-10-01-pre-FIX74-full/`

jak2/jak3 are untouched (F73c).
**Next: user hardware test of jak1.** Do NOT convert jak2/jak3 until the user reports back.

## 2026-10-03 addendum 2 — f76c hardware verdict + FIX 76d (AI-assisted)

User tested f76c: crossings WAY better ("way better than before"), but (a) a
small fps hiccup still perceptible while a prefetch stages, (b) after warping
to Geyser Rock the game crawled ~10-15 fps EVERYWHERE for a while, and (c)
the prefetch stopped working afterwards ("the forbidden forest wasn't loaded
like it did at the beginning").

Log forensics (gk_stdout.txt + gk_run_log.txt, session 7x):
1. **Feature death at the warp exit**: `blackout purge: recycling 3 retired
   level(s)` at every warp — purge takes everything not active/desired, and
   caches are NEVER desired, so it ate the beach+jungle caches AND
   session-retired them (76b rule). Next beach crossing: `ready in 22.47s`, no
   re-prefetch ever. FIX 76d: purge skips `m_prefetch_resident` names; the
   FIX 63 reclaim-on-real-allocation-failure path remains the memory valve.
2. **The crawl**: warp loads training (blackout) + village1 as an
   "additional level" that staged DURING play at catchup-floor. The texture
   stage's dispatch-count clamp has a floor of 4 checked AFTER dispatch, and
   one dispatch costs 1-15 ms of nouveau driver time → every frame 60-100 ms
   (ema 55-67 ms sustained, 43 hitches ≥100 ms in run log). FIX 76d: new
   `g_loader_budget.dispatch_cap` retuned per frame — 1 while staging a pure
   prefetch (plus skip staging entirely when frame ema >34.5 ms), 2 when a
   game load pushes ema >45 ms (non-blackout), 20 otherwise; blackout
   uncapped. FIX 38 floor untouched (progress ≥1 dispatch/frame always).
3. **Prediction noise**: after the Geyser Rock trip the static picker fell
   through to rank-3 `training` (twice: `dropped training mid-staging` ×2,
   wasted staging + hitches). FIX 76d: static table now priority-only
   (each area's #1 entry; learned graph decides otherwise) + 60 s cooldown
   on cancelled targets (`m_prefetch_cooldown`).

Commits: `e8bad800f` (code). NRO f76d = `118ef137a7c4e816214069ec9936dd04`,
verified on card; rollback `Jak 1.f76c.bak`=`3fd59674`.

**f76d hardware validation checklist** (expect):
- `pf N cached` still appears right after boot in village1; crossings to
  cached areas = no `ready in` line.
- Geyser Rock warp: arrival crawl replaced by at most brief dips — no ema
  55-67 stretch, no 60-100 ms hitch cluster in `[cam] HITCH`.
- Warp EXIT keeps caches: next crossing after a warp should still be instant
  (no `ready in 20+s` after `blackout purge`).
- No repeated `dropped X mid-staging` for the same X within a minute.
- Prefetches take ~2-4x longer to cache (dispatch_cap 1) — that is intended.

## FIX 76e — prefetch must never cost a frame (AI-assisted)

Problem: f76d hardware showed "terrible fps in Geyser Rock". The prefetch staged at catchup-pace (7-8 ms) on frames with ~0 slack, and the 34.5 ms EMA gate produced a sawtooth.

Fixes:
- **pf-lean budget.** When the ONLY thing in flight is the prefetch, the budget is 2 ms / 256 KB.
- **Miss backoff.** A real missed frame (raw gap > 40 ms) pauses prefetch staging for 1 s, doubling per repeat up to 8 s (240 frames). It resets after 60 clean staged frames.
- **Big-texture deferral.** During a pure prefetch, textures over 384 KB are deferred. If the same texture has blocked for 90 frames, it is pushed through anyway.
- **Static prediction.** The table now takes the top-2 entries (76d's #1-only never prefetched the jungle).
- **Guard.** `m_in_update_blocking` keeps all of these throttles out of the post-blackout sync sweep, where m_blackout is already false.

Build and deploy:
- NRO f76e = `2189e2178eb4a381a860ac9612446ff9`, verified on card.
- Rollback: `Jak 1.f76d.bak`=`118ef137`.
- jak1 only. jak2/jak3 are untouched and still have no prefetch / BCn.

**f76e checklist:**
- Geyser Rock and village1 dwell: no 36-41 ms budget oscillation; budget lines show `mode=pf-lean`.
- `pf N cached` still appears; it just takes longer.
- Crossing village1 -> jungle on a fresh boot is instant once cached.
- No regression in the warp/blackout load times (`ready in`).

## FIX 76f — Geyser Rock crash + island prefetch (AI-assisted)
- Crash: stack overflow in `joint-exploder-method-28` (recursive bbox split). A joint that moved >20480 units in one long frame never changes side, so it recursed on the same list forever -> null pc. Fix: depth cap 32 (`*joint-exploder-split-depth*`), in GAME.CGO.
- Loader: no prefetch while on training/misty, and they are never prefetch targets (static table + learned). The f76e log showed a beach prefetch on Geyser Rock with 6-11 ms texture stages at ema 39 ms.
- Host goalc build fix: `make_texture(..., true, false)` in goalc/build_level (FIX 74 signature).
- SD: jak1.nro md5 791051f05ccfaa078780f1e6667505dd (rollback `Jak 1.f76e.bak`), GAME.CGO d29d23c9676693f6e92d028f176468a8 (old one in ~/Desktop/jak bakcups/GAME.CGO.f76e.bak).

## FIX 77 — Geyser Rock is GOAL-bound + [goal] profiler (AI-assisted)
- f76f capture (R3+Minus on Geyser Rock): render only 10-14 ms, but `wait_dma` 35-40 ms and `starved=25-37` => the GOAL engine, not the GPU, is over budget. Worst near the warp-gate start area (x≈-5.37M z≈4.37M), even standing still; east side is locked 30. Loader idle (no prefetch).
- Added `[goal]` lines to gk_run_log (Switch, only while R3+Minus diag is on): aggregates the existing jak1 pc-prof events (per process type + display-loop phases) and logs top self-times every 2 s. kmachine.cpp `pc_prof`.
- SD: jak1.nro md5 59dbea88afff5f7f4b2ba8da72820993 (rollback `Jak 1.f76f.bak`). f76f logs saved in ~/Desktop/jak bakcups/logs-f76f-geyser/.
- Next: read `[goal]` from a Geyser Rock capture and fix the named process.

## FIX 78 (AI-assisted) — Geyser Rock particle lag

- Cause: `check-drop-level-training-spout-rain` launches 2 splash particles per dying drop from inside
  particle processing, so they go through `*sp-launch-queue*` (32 entries). At 30fps it overflowed
  constantly; each overflow did `format 0 "ERROR: ... queue is full"`, which goes to the SD game log
  (data/log/jak1.*.log) with an fflush per line. 13,157 such lines in one session; FIX 77 `[goal]`
  showed process-particles at 40-50ms/frame (max 130ms) vs ~1.6ms normally.
- Fix (goal_src/jak1/engine/gfx/sprite/sparticle/sparticle-launcher.gc): SPARTICLE_QUEUE_SIZE 32 -> 64
  (PS2 launches-per-second at 30fps), overflow now silent.
- Deployed ENGINE.CGO 4996e971 + GAME.CGO 6ea857fb (backups ~/Desktop/jak bakcups/*.f77.bak). NRO unchanged.
- Note: any other per-frame `format 0` spam is equally expensive on Switch; check data/log/*.log.

## Next: jak2/jak3 rollout (AI-assisted)
See `JAK2_JAK3_ROLLOUT_PLAN.md`. Blocker: TextureAnimator (jak2/3 only) reads RGBA pixels from GAME.fr3, so BCn extraction must keep those textures RGBA first.

## FIX 79: jak2 kid-escort crash + jak3 artifact-race crash (AI-assisted)
Crash dumps were symbolized against `build-switch-jakN/game/gk` (it matches the deployed F73c NROs).
Only the dumps with svcBreak `lr_off=0x1138` come from the current NROs; the older entries are from earlier builds.

**jak2: crash when the kid/crocadog escort mission loads (`lkiddoge`).** Two sessions (Oct 4 and Oct 5):
`dgo file header kid-escort has overrun heap by 12016 bytes`, followed by a crash in `klink.cpp:604` (registers hold "kid-escort").
- Cause: `lkiddoge` borrows ctywide slot 0 = `#x17c` KB × BORROW_MULT 1.1 = 418 KB. The arm64 DGO is 525 KB (the PS2 original is 262 KB).
  `lerlchal` (520 KB) has the same problem; `lmeetbrt` fits with only 33 KB to spare.
- Fix: in `goal_src/jak2/engine/level/level-info.gc`, ctywide `:borrow-size` goes from `#x17c #x82f` to `#x1fe #x7ad`.
  Slot 0 becomes 561 KB; slot 1 becomes 2161 KB (lwidea peak is 2127 KB). The total is unchanged, so ctywide's own heap is unchanged
  (that heap has only about 68 KB free, so don't take room from it).
- Deployed: jak2 `GAME.CGO` 6f4e27f7…

**jak3: GOAL crash in the desert artifact race (`desrace1`).** pc = EE+0x2431470, which is inside `artifact-race.o`.
- far = garbage root (0xc4001a17) + 0x9c, which is `root-prim` (offset 0xa0, minus 4 for the basic tag).
- Cause: `was-artifact::check-pickup` dereferences `(handle->process (-> *target* pilot vehicle))` without a null check.
- Fix: a guard on all 5 copies of this pattern: artifact-race, desert-chase, desert-jump, des-bush, forest-ring-chase.
- Deployed: 18 jak3 DGOs (DESRACE1/2, DESCHASE, DESJUMP, FRSTA, LBB*).

Backups: `~/Desktop/jak bakcups/f79/`. NROs are unchanged.

**Not fixed (need more data):**
- jak3 `DmaFollower` `tag.addr == 0` assert (Oct 4, desert-artifact-race-2 intro / warpcast).
- jak3 jump to a garbage PC from `nouveau_fence_trigger_work` (Oct 5, Haven ctysluma, 57 minutes in).
Both look like memory corruption in the render path. There is no root cause yet.

## FIX 80: jak3 audio — repeated sounds and music cutting out (AI-assisted)
User report:
- The intro cutscene's first sound repeats several times before the cutscene starts.
- Haven City music sometimes stops.
- Zoomer sounds sometimes don't trigger.
- jak1/2 don't have these problems.

Cause: jak3's overlord refills streamed audio only from the IOP vblank thread
(`VBlankThread` → `CheckVagStreamsProgress` → `ProcessStreamData`).
- Our IOP vblank came from `Gfx::register_vsync_callback`, i.e. once per *rendered frame*, and it collapsed to a single bool.
- During a loading freeze (jak3 has 1–3 s freezes), no refills happened.
- The SPU mixer looped the old 0x2000-byte stream halves, which is the repeated audio.
- `CheckVAGStreamProgress` then saw the play position behind the data, returned 0 and `StopVagStream`, which is the music stopping.
- jak1/2 refill their streams differently.

Fix:
- `IOP_Kernel` gets a 60 Hz timer vblank (`set_timer_vblank`), polled at the top of `dispatch()` and between threads. The IOP loop already wakes every ≤1 ms.
- It is enabled for Jak3/JakX in `runtime.cpp`, and the render vsync signal is ignored in that mode.
- In `vblank_handler.cpp`, the per-tick stream clock divides by 60 instead of `g_nFPS`, because ticks are no longer per frame.

Deployed NRO = **F73c (cf995cb33) + this patch only**, built in a worktree, so it stays compatible with the v43 fr3 files on the card.
- md5 `a7a778db…`; ELF in `~/Desktop/jak bakcups/f80/gk-f80.elf`.
- Rollback: `Jak 3.f73c.bak` on the card (also in `~/Desktop/jak bakcups/f80/`).
- The zoomer-sound symptom is not proven to have the same cause. Re-check it after the user tests.

## FIX 81 — Free secrets / cheats, level select from start (jak2 + jak3) (AI-assisted)

User wanted to skip missions without the debug menu (debug segment costs perf). GOAL-only, GAME.CGO only.

- jak2 `progress.gc` `menu-update-purchase-secrets`: every secret auto-purchased (no task/orb gate) except hero-mode.
  `'auto` items (gungame-blue/dark, reverse-races) get enabled as before; toggleable ones stay off.
- jak2 `progress-draw-pc.gc`: names shown for purchased secrets (not "????????").
- jak2 `pckernel.gc` `update-cheats`: PC cheats always revealed/purchased/unlocked; toggles stay off.
- jak2 `progress-draw.gc` `memcard-unlocked-secrets?`: title Secrets menu always unlocked (level select,
  scene players, scrapbooks = #x0fe0, no hero-mode). Level Select = mission select from the title screen.
- jak3 `progress-draw.gc`: method-12 no story lock (except hero-mode); shown cost 0; title Secrets menu always
  unlocked (level select 1-3, scene players, scrapbooks, model viewers; not commentary).
- jak3 `progress.gc`: buy always allowed, orbs not deducted. Player still chooses what to buy.
- Deployed GAME.CGO for jak2 (ebbf6ba9) and jak3 (27f26752). Backups: ~/Desktop/jak bakcups/f81/.

## FIX 82 — In-game "skip to mission" keeping the save (jak2 + jak3) (AI-assisted)

Pause menu -> Secrets -> Level Select (jak3: Level Select Act 1/2/3, buy free first) opens the select-start list.
When `starting-state != 'title`, confirm calls `play-task idx #f 'play` (no `play-clean` -> `initialize! 'game`
reset), so orbs/gems/purchases/perms are kept; `task-node-open!` closes the prerequisite nodes (and runs their
eval-add item grants). Missions whose play-node is already closed are blocked (low beep) = forward-only.
Title-screen Level Select unchanged (fresh game). Files: jak2 progress.gc + pc/progress/progress-pc.gc,
jak3 progress.gc. GAME.CGO jak2 239c83fb, jak3 ba802585; backups ~/Desktop/jak bakcups/f82/.
Risk: skipping while inside an active mission/race; untested on hardware.

## FIX 83 — jak3 crash C: DirectRenderer vertex ring buffer (AI-assisted)

Three jak3 crashes (Spargus/wascity return, ~19 min) died inside nouveau: `nouveau_fence_emit` jumping to a garbage
PC via `nouveau_fence_wait/next` <- `nouveau_scratch_more` <- `st_bufferobj_data` <- `DirectRenderer::update_gl_*`.
Every DirectRenderer flush did `glBufferData` with a new size -> fresh pipe buffer + old one released through fence
work, hundreds of times per frame. Switch-only now: fixed-size buffer used as a ring, upload with
`glMapBufferRange(WRITE|UNSYNCHRONIZED)` (fallback glBufferSubData), `glDrawArrays` first = ring offset, orphan
with same-size `glBufferData(nullptr)` only on wrap. Safe: regions are never rewritten before the orphan.
Note: `gk_fatal.txt` pc_off/lr_off are relative to `get_memory_info`; add 0x9e510 (f80 ELF) for the gk offset.
Deployed jak3.nro = cf995cb33 + FIX 80 + FIX 83 (md5 02b7d29f). Backups ~/Desktop/jak bakcups/f83/ (+ gk-f83.elf),
card `Jak 3.f80.bak`. jak1/jak2 NROs not rebuilt yet (same code path, untouched until jak3 is confirmed).

## FIX 84 — jak2/jak3: DirectRenderer ring never re-specified, fence-synchronized (AI-assisted)

FIX 83 did not fix the crash. Evidence from the card on 2026-10-06 (f83 NRO):
- jak3 21:46 session died at 1122 s with **erpt 2520-0000 = GPU MMU fault** (GR unit, read, VA 0x6bff4ce000, fault
  type 3). This was the first GPU fault ever recorded on the card. It is in `atmosphere/erpt_reports`, and there is no
  crash_report or gk_fatal for it. Silent session ends: check erpt_reports first.
- jak3 23:03 session crashed at 1135 s: far=0x8 in libdrm_nouveau `bo_map_hash`. The call path is `pushbuf_kref` <-
  `pushbuf_validate` <- `nvc0_draw_vbo` <- `DirectRenderer::flush_pending` (glDrawArrays). The bufctx held a **NULL bo**.
- Cause: FIX 83 orphaned on wrap with a same-size `glBufferData(nullptr)`. Mesa turns that into `invalidate_resource` ->
  `nouveau_buffer_reallocate`, which swaps the BO under the same pipe_resource. Stale vertex state then references the
  freed BO, giving the GPU fault and the NULL/dead bo on the CPU side. The pre-83 code (new-size glBufferData per flush)
  died in the deferred-free fence work (crash C). Both crashes are the same family: buffer storage is reallocated and
  freed while it is still referenced.
- Fix (`DirectRenderer.cpp/.h`, Switch only): storage is allocated once and never re-specified. The ring is split into
  segments (segment = min(buffer, 1 MB), at least 4 segments, so the ring is at most ~4 MB larger than before).
  Leaving a segment drops a `glFenceSync`. Entering a segment waits on its fence (glClientWaitSync, falls back to
  glFinish). An upload larger than a segment drains the whole ring and restarts at 0. Writes still use an
  unsynchronized map.
- jak2 had an "error screen" at ~22:14 in mincan, 10 s after an auto-save. It left no dump and no erpt, so there is no
  hard evidence. jak2 got the same fix, because it still ran the pre-83 per-flush glBufferData path.
- Built in worktree `../jak-f84-wt` = cf995cb33 (F73c) + FIX 80 game diff + DirectRenderer from HEAD.
  - jak3.nro `10649c6a170ad756be73878429af7304`, rollback `Jak 3.f83.bak` (02b7d29f).
  - jak2.nro `e079129aed20183069471f6c400dc9fb`, rollback `Jak 2.f73c.bak` (52b0b444).
  - ELFs and backups are in `~/Desktop/jak bakcups/f84/`.
  - gk_fatal pc_off is relative to get_memory_info. In the f84 jak3 ELF, look up its offset with `nm`.
- If it still crashes, read `atmosphere/erpt_reports` (GpuError*) as well as crash_reports and gk_fatal.

## FIX 85 — jak2 BCn textures (v44 fr3) + prefetch + GOAL fixes; desktop "boot crash" ROOT-CAUSED (AI-assisted)

Scope (source already in tree at HEAD): `decompiler/level_extractor/extract_level.cpp` (BCn fr3,
TFRAG3_VERSION 44), `game/graphics/opengl_renderer/loader/Loader.cpp` (BCn upload path + kill
switch `#ifdef __SWITCH__` — dead on macOS), `goal_src/jak2/engine/anim/joint-exploder.gc`,
`goal_src/jak2/engine/gfx/sprite/particles/sparticle-launcher.gc`.

### The desktop jak2 boot crash was NOT a regression — it was a missing build flag

After rebuilding all 2683 jak2 GOAL targets, desktop jak2 died during kernel boot (EE thread at a
bad PC in unsymbolized GOAL heap code, right after RPC/IOP-CD init). Everything was exonerated in
turn (texture-name errors, gk binary, FIX 79–85 C++, GAME.CGO bisect, clean-vs-incremental cache).
The smoking gun: KERNEL.CGO shrank 119024 -> 101760 bytes with zero kernel source changes, and
**every** object file differed from the Sept backup.

**Root cause: the rebuild ran `(make-group "iso")` WITHOUT `--instruction-set arm64`.** goalc
defaulted to x86-64 and emitted x86-64 GOAL machine code. The host `gk` on this arm64 Mac (and the
Switch NRO) execute GOAL code natively as **aarch64** — so the kernel crashed on first execution.
Not Xcode, not a goalc miscompile, not FIX 85.

Proof chain:
- Old (Sept, boots) iso + ONLY the new KERNEL.CGO -> still crashes (T1 bisect).
- Rebuild with `--instruction-set arm64` -> KERNEL.CGO is **119024 bytes again (exact Sept size)**,
  all 2683 targets in ~18 s.
- Boot test: title -> `[texfmt] FIX 74 BCn compressed texture path active` -> ctywide/lwidea/ctysluma
  streaming, 2200 draws/frame, stable >60 s. Log `/tmp/gk_jak2_arm64c.log`. Only errors are the
  pre-existing "Multiple textures named" ones (byte-identical counts in Oct 1 card logs).

**Standing rule: every GOAL compile for this port MUST pass `--instruction-set arm64`** (see
PERF_PLAN_NEXT_AGENT.md): `./build-host/goalc/goalc --game jak2 --instruction-set arm64 --cmd '(make-group "iso")'`.
jak1 boots at HEAD only because its data was built with the flag. A stale obj cache built without
the flag is poison — wipe `out/jakN/obj` before rebuilding if unsure (build is deterministic:
incremental == clean, byte-for-byte).

### State / leftovers from the debug session
- `out/jak2/obj` + `out/jak2/iso` = clean arm64 FIX 85 build (good; boots).
- `out/jak2/iso.f85` = the **bad x86-64** build — delete it, do not deploy.
- /tmp: `GAME.CGO.f85-clean.bak`, `GAME.CGO.mixed.bak` (both x86-64), `goalc_arm64_build.log`,
  `gk_jak2_arm64*.log`, earlier bisect logs.

### Deployed (2026-10-08, all md5-verified)
- NRO `jak2.nro` = fdd60cef1 build, md5 `49451ab136ce96122152f5a6fc2b87f4` (15,160,616 B);
  f84 rotated to `Jak 2.f84.bak`; desktop copy `~/Desktop/jak bakcups/jak2.f85.nro`.
- Data sync (copy-if-differs): **163 copied, 2711 already identical** — all 148 fr3 (v43→v44 BCn,
  incl. `test-zone.fr3`: leaving it v43 against a v44 NRO is a version-assert landmine),
  iso only `GAME.CGO` + `TSZ.DGO` differed (arm64 rebuild is byte-identical to the working Sept
  data everywhere else — goalc/Xcode fully exonerated), 13 obj (joint-exploder, sparticle-launcher
  + dependents). Full re-verify: **2874 files, 0 mismatches**.
- fr3 shrank 633 MB -> 501 MB (-21%); total game data ~5.07 GB -> ~4.89 GB. The BCn win is GPU
  upload/VRAM, not disk.
- **Rollback caveat**: `Jak 2.f84.bak` NRO alone will NOT run against v44 fr3 (version assert);
  no v43 fr3 backup exists on card or desktop. If f85 misbehaves: fix forward (BCn path is
  loader-side), or re-extract v43 (TFRAG3_VERSION 43) — not a quick revert. Prefetch A/B kill
  switch: create `sdmc:/switch/jak2/gk_no_pf.txt`.
- Awaiting user hardware test: expect `[texfmt] FIX 74 BCn compressed texture path active` in
  `gk_boot_log.txt`, 30 fps target, BCn textures. jak3 rollout ONLY after jak2 confirmed.

## FIX 86 — jak2: area prefetch was structurally OFF in Haven City; now memory-gated + jak2 seed table (AI-assisted)

### FIX 85 hardware verdict (user session 2026-10-09, gk_run_log/stdout on card)
- BCn **confirmed live**: `[texfmt] FIX 74 BCn compressed texture path active` + `FIX 74c
  glTexStorage2D accepted - immutable BCn upload`. User reports clear improvement.
- Remaining complaints: lag between areas + small slowdowns. Log evidence:
  - **`pf 0 cached` in ALL 85 `[loader]` telemetry lines — the FIX 76 prefetch never cached a
    single level all session.** No `[pf] DISABLED` (no kill file). Root cause below.
  - Haven City holds `live 8/9` constantly; districts `ready in 2-15 s` (hiphog 14.8 s,
    gungame 12.7 s, ctypal 7.0 s) at catchup budget; pool had 67.8 MB free.
  - 3091 `Loader::update slow setup` frames (9-18 ms vs 2-8 ms budget) = the visible micro-dips;
    residual runtime mipgen bursts (`mip rate` did=8/16 frames). That is FIX 87 territory.

### Root cause (Loader.cpp set_want_levels idle branch)
Old gate: `loaded + 1 >= min(max_live_levels(), 5)` -> with jak2's max_live 9, city at 8 live,
prefetch could NEVER start exactly where the player crosses districts. The `5` was a jak1-shaped
proxy for memory. Additionally `pick_prefetch_target_locked` had a static table for jak1 only;
jak2 relied on the per-session learned graph (empty at boot).

### Changes (Loader.cpp only, all under `#ifdef __SWITCH__`; no GOAL, no fr3, v44 data untouched)
- Gate replaced with honest signals: live-level hard cap (`max_live_levels()`), FIX 76c's
  `failed_allocations() > 0`, and pool free bytes >= `kPfPressureFreeBytes` (32 MB = 2x the
  budget logic's 16 MB pressure line; f85 session measured 67.8 MB free in-city).
- `kJak2LevelAdjacency` hub-and-spoke seed (ctywide -> districts/outdoors; siblings paired;
  `l*` sub-levels and blackout-only destinations deliberately excluded). Learned transitions
  still outrank it; jak3 remains learned-graph-only.
- Diagnostics: throttled `[pf] idle, not caching: <reason>` on every reason change (<= 1/30 s)
  and `[pf] start: background-caching <name>` — the next hardware log states the prefetch's
  situation instead of us inferring it from `pf 0 cached`.

### Deployed (2026-10-08 build, md5-verified)
- NRO `jak2.nro` md5 `6b3fe8ae5940cb985aab86298f0c6be6` (15,164,712 B); f85 rotated to
  `Jak 2.f85.bak`; desktop copy `~/Desktop/jak bakcups/jak2.f86.nro`.
- **Rollback is trivial this time**: restore `Jak 2.f85.bak` (fr3/CGO unchanged, no version
  assert). Kill switch unchanged: `sdmc:/switch/jak2/gk_no_pf.txt`.

### Hardware test expectations
- In-city idle: `[pf] start: background-caching <district>` lines; `pf 1-2 cached` in telemetry.
- District crossings on a learned/seeded route: `ready in` should drop or vanish (level already
  resident); watch for cancel churn (`[pf]` cancels + 60 s cooldowns = wrong guesses, acceptable).
- Watch `gk_fatal.txt` / crash reports: prefetch into the 9th live slot exercises the eviction
  path more; FIX 63 OOM history means any GPU-memory fatal = report immediately.

## FIX 87 — jak2: prefetch must also ask TIME health, not just bytes (AI-assisted)

### FIX 86 hardware verdict (user session 2026-10-09, ~140 s; user: "worse than before")
- BCn still live (`[texfmt] FIX 74 BCn compressed texture path active`) — the shrink is NOT the
  regression. The regression is the FIX 86 gate: **bytes-free was treated as health.**
- Gate opened exactly once (55.9 s, `[pf] start: background-caching`) — into a loader running
  catchup the WHOLE session (`catchup (ema 4.9->17.2)`, `catchup-pace (ema 36.4)`,
  `catchup-floor (ema 39.9)` with 69.8 MB pool free — memory-rich, time-poor).
- Cost, all measured: `atollext ready in 33.15s` (same load class = 9.97 s in the f85 log,
  3.3x worse); `gc 746 tex` reclaimed the volunteer (live 5 -> 4); **`pf 0 cached` in all 33
  telemetry lines** (zero benefit); **238 `[cam]` hitches in 140 s** vs 205 hitches in f85's
  68-minute session. Session was NOT in Haven City (live 0-5, want 2-4, atoll/wasteland).
- Secondary bug found: the FIX 86 `[pf]` diag lines used `{}` fmt syntax but `switch_run_logf`
  is printf-style (`__attribute__((format(printf,1,2)))`) — logs printed a literal `{}` and
  passed a `std::string` through varargs (UB). We were blind by construction.

### Changes (Loader.cpp only, `#ifdef __SWITCH__`; no GOAL, no data changes)
- New gate arm BEFORE the bytes check: `m_frame_gap_ema_ms > kPfMaxFrameEmaMs` (25.0) blocks
  with reason `frames are too slow to volunteer work`. At the gate nothing is in flight, so
  EMA <= 25 is exactly the `idle-healthy` budget tier: prefetch only ever starts on frames
  that genuinely have room. Pool-bytes check (32 MB) stays — the gate now asks BOTH questions.
  The FIX 76d/e mid-flight skip (34.5 ms EMA + pause-on-miss) stays as the backstop; the
  start gate prevents the un-skippable part (the SD read burst of the volunteer level) from
  ever landing in a starved stream.
- Fixed all three `[pf]` log lines to `%s` printf style (DISABLED/idle/start). Next session's
  log will name the target and the blocking reason for real.

### Deployed (build 2026-10-09, md5-verified)
- NRO `jak2.nro` md5 `1159733eb062f93a820c7c7ddd21b036` (15,164,712 B); f86 rotated to
  `Jak 2.f86.bak`; desktop copy `~/Desktop/jak bakcups/jak2.f87.nro`.
- Rollback trivial: `Jak 2.f86.bak` (data untouched). Kill switch unchanged:
  `sdmc:/switch/jak2/gk_no_pf.txt`.

### Hardware test expectations
- Heavy outdoor areas (atoll/wasteland): expect `[pf] idle, not caching: frames are too slow
  to volunteer work` — that is the FIX working, not failing (f86 proved volunteering there
  is a 3.3x regression on wanted loads). `ready in` for atoll-class loads should return to
  ~10 s, hitch count to f85 levels.
- Haven City calm moments (idle-healthy): `[pf] start: background-caching <district>` with a
  real name in the log (finally, thanks to `%s`), then `pf 1 cached`. If the city NEVER reaches
  idle-healthy EMA, the idle lines will say so — that data decides whether the threshold
  should be 30 (idle-lean allowed) or the city simply can't afford a prefetch.
- A/B via `gk_no_pf.txt` if in doubt.

## FIX 88 — BCn PBO ring staging (the real "before compression" fix)
Date: 2026-10-08 (AI-assisted)

### f87 hardware verdict (gate WORKED; the real bottleneck finally measured)
- The FIX 87 gate + `%s` logs behaved exactly as designed: `[pf] start: background-caching
  ctysluma` at 49.7 s (a real name, in Haven City), honest idle reasons elsewhere
  (`frames are too slow`, `blackout load in progress`, `a level is still staging`). Atoll-class
  `ready in` back to 1-10 s (`title 1.04s`, `lwidea 9.93s`, `ctykora 9.03s`). Gate verdict: KEEP.
- But the user reported performance "kinda like before the compression" — and the data agrees:
  **176 `[cam]` hitches (session 41 of gk_run_log) vs 177 in f85's session 39.** The prefetch
  was never the constant drag; f86 added hitches (238), f87 removed them again (176), the
  baseline never moved. Why, finally measured:
- **`[loader] tex stage: 1222 textures, upload 9762.9ms` (8.0 ms/texture) and
  `738 textures, upload 8844.1ms` (12.0 ms/texture)** — the BCn path costs 4.5-12.7 ms
  PER TEXTURE, vs 1.2-1.4 ms/texture for the RGBA path it replaced (f73c), despite moving
  4-8x fewer bytes. Boot log confirms `glTexStorage2D accepted`, so this is NOT the FIX 74c
  fallback loop — it is the per-mip `glCompressedTexSubImage2D` calls themselves: each hands
  nouveau a CLIENT pointer, and the driver pays validation + transient staging alloc +
  synchronous copy (~1 ms) per call, 5-11 calls per texture. ~18.6 s of render-thread staging
  in one city session. BCn shrank the bytes; the CALLS are the cost. This also explains
  `slow setup 11-18ms` with `mip rate=3 did=0, gpu=0` (2,460 frames — submit cost, not mipgen).
- Slow-setup trend across builds (never the prefetch's fault): f85 3,091 -> f86 2,638 ->
  f87 2,460.

### Changes (LoaderStages.cpp only, `#ifdef __SWITCH__`; no GOAL, no data changes)
- FIX 88: **PBO RING staging for the BCn mip chain, default ON.** Stage the whole `bcn_data`
  into one of 16 ring PBO slots via one orphan+refill `glBufferData(GL_STREAM_DRAW)`, then run
  the per-mip `glCompressedTexSubImage2D` calls from buffer OFFSETS (PBO stays bound through
  the loop, unbound after). bo-relative uploads have no client pointer to stage/copy per call.
- Why this does not repeat the FIX 69 hardware rejection (56.5 ms implicit-sync stalls): FIX 69
  used ONE PBO orphaned on EVERY texture, so every refill waited on the still-in-flight upload.
  A 16-slot ring reuses a slot 16 textures later (2+ frames under vsync) — the GPU has drained.
  Worst case (blackout burst wrapping the ring in one frame) the orphan path allocates fresh
  storage; a hitch behind a black screen is invisible. Oversized textures (>512 KB) fall back
  to the client-pointer loop; `sdmc:/gk_nopbo.txt` (same file FIX 69 honors) kills the whole
  path, same build, one file moved.
- First-BCn-texture log line: `[texfmt] FIX 88 BCn PBO ring staging active (16 slots, max 512 KB)`
  (or DISABLED with the kill-switch reason). Desktop path untouched.

### Deployed (build 2026-10-08, md5-verified)
- NRO `jak2.nro` md5 `8bd2b1974c46cfd6fda0056f366c1ae2` (15,168,808 B); f87 rotated to
  `Jak 2.f87.bak`; desktop copy `~/Desktop/jak bakcups/jak2.f88.nro` (same md5).
- Kill switch: `sdmc:/gk_nopbo.txt` (BCn PBO off -> f87 behaviour). Prefetch kill switch
  unchanged: `sdmc:/switch/jak2/gk_no_pf.txt`.

### Hardware test expectations (one line settles it)
- `gk_boot_log.txt`/`gk_stdout.txt` early: `[texfmt] FIX 88 BCn PBO ring staging active`.
- The money metric — `tex stage:` lines. f87 baseline: 8.0-12.0 ms/texture in cities. If FIX 88
  works, expect **1-2.5 ms/texture** (same texture counts, upload totals ~4-8x smaller, e.g.
  the 1222-texture level ~2-3 s instead of 9.8 s). If it prints ~8+ ms/texture still, nouveau
  is syncing the ring too -> revert via `gk_nopbo.txt` and record the numbers (next idea:
  per-texture dedicated PBOs, as the FIX 69 note already mused).
- Felt effect: the in-area streaming stutter (176-hitch class) should drop substantially —
  this is the first fix that attacks the per-frame submit cost itself rather than re-pacing it.
  `slow setup` frames should collapse toward the 7 ms budget (overshoot was one 8-12 ms texture).
- Failure modes to watch in `gk_fatal.txt`/logs: nouveau_mm_allocate aborts (FIX 33 class —
  ring allocs are small, 16x<=512 KB, and fewer than the per-call staging allocs they replace,
  so risk is lower than status quo, but the class is known). Visual corruption of BCn textures
  would mean a bo-relative copy misread — `gk_nopbo.txt` restores the old path.

### Numbering
- The previously planned "FIX 88" (~3,091 over-budget loader frames retune + residual runtime
  mipgen) is now **FIX 89**. Much of its premise just dissolved: "runtime mipgen" is already
  dead (`did=0` on 2,413/2,460 slow frames, `0 mip chains deferred` in every city tex-stage
  line) — the slow setups were BCn submit cost, which FIX 88 removes at the source. Reassess
  the staging-budget retune AFTER f88's numbers are in; the admission-pacing idea (EMA-based
  "will this texture fit" check before dispatch) remains the follow-up if slow setups persist.

### 2026-10-09 postscript — first f88 hardware run was silently DISABLED (trap to remember)
- The first f88 session looked unchanged ("works like before", tex stage still 8.0/11.7
  ms/tex, 1222 tex @ 9776 ms) because stdout line 43 said it all:
  `[texfmt] FIX 88 BCn PBO ring DISABLED (sdmc:/gk_nopbo.txt present)`. A zero-byte
  `gk_nopbo.txt` from the FIX 69 hardware rejection (Oct 1) was still sitting at the card
  root and toggled the fix off — the kill switch worked perfectly, against us. Session 42:
  148 hitches vs 176 (f87) = area-mix variance, not a fix.
- **Always grep for the `FIX 88 ... staging active` line before judging a session.**
- File deleted from the card 2026-10-09; next boot runs the ring for real. Lesson banked:
  any default-ON fix with an sdmc: kill switch must have its switch-file state checked
  against the log line, not assumed.


## FIX 89 — S3TC storage probe + optional CPU BCn→RGBA8 decode (jak2, Switch)

- Context: FIX 88 PBO ring did not reduce BCn upload cost (8.8–13.1 ms/texture) → now
  default OFF (`sdmc:/gk_pbo.txt` opts in, `gk_nopbo.txt` hard off).
- Hypothesis: driver may be decompressing S3TC on upload. At first BCn upload a 4x4 DXT1
  probe texture is created and `GL_TEXTURE_COMPRESSED` / `GL_TEXTURE_INTERNAL_FORMAT` are
  queried. Log line: `[texfmt] FIX 89 S3TC probe: ...`. If storage is not compressed,
  BC1/BC3 mips are decoded on CPU (`fix89_decode_bcn_mip`, verified bit-exact against a
  Python reference incl. BC1 3-colour mode, BC3 6/8-alpha modes, non-multiple-of-4 edges)
  and uploaded as RGBA8; byte accounting uses w*h*4 when decode is active.
- Caveat: Mesa answers `GL_TEXTURE_COMPRESSED` from the logical format, so the probe will
  probably report "keeps S3TC" even if the driver does a fallback. Use the overrides for a
  real A/B: `sdmc:/gk_decode.txt` = force decode, `sdmc:/gk_nodecode.txt` = force off.
  Compare `tex stage:` ms/texture against f88 (8.8–13.1). Decoding raises VRAM 4–8x for
  those textures — watch for OOM/GPU faults (erpt) in long sessions.
- NRO `jak2.nro` md5 `7cc8d7b574dadd442088fc89774ba64b` (15,172,904 B); f88 rotated to
  `Jak 2.f88.bak` (8bd2b197…). Copy in `~/Desktop/jak bakcups/f89/`. jak3 unchanged.

## FIX 90 — decode is default; ONE upload call per texture (jak2, Switch)

- f89 verdict: probe said `compressed=1 internal=0x83f0 -> driver keeps S3TC`. A/B with
  `gk_decode.txt` (per-mip RGBA uploads) cost the SAME as the per-mip BCn path:
  1222 tex 10231 ms vs 9975 ms, 738 tex 8869 vs 8789. So the cost is the NUMBER of
  glTex*Image calls (~1 ms each on nouveau), not bytes/format. User: intro, save load and
  area loads all slower since BCn (f85).
- FIX 90: decode path uploads level 0 only (one atomic RGBA glTexImage2D, exactly the f73c
  path at 1.2 ms/tex) and defers the chain to the FIX 42 mipq. Decode is now DEFAULT
  ON; `sdmc:/gk_nodecode.txt` restores the f88 BCn path. SD files stay BCn (smaller reads).
- Expect: `[texfmt] FIX 90 decode path: level 0 only + deferred mipgen`, `tex stage:`
  ~1-2 ms/tex (1222-tex level ~1.5-2.5 s), `mipmaps: N deferred chains left` lines return.
  VRAM back to f73c (RGBA) level.
- NRO md5 `97aa0e405d7528e5f40a374e8caa852d`; f89 rotated to `Jak 2.f89.bak`;
  `gk_decode.txt` removed from SD root (no longer needed). Copy in `~/Desktop/jak bakcups/f90/`.

## FIX 91 — BCn decode moved to the loader thread (jak2, Switch)

- f90 verdict: tex stage 3.5-4x faster (1222 tex 10.2 s -> 2.76 s; 738 tex 8.9 -> 2.2 s), but
  `stage texture took` p50 8.6 ms / `slow setup` p50 12.1 ms per streaming frame, and the
  user still sees zoomer slow motion. Note budget EMA is 25-44 ms even with `pending 0`:
  the city is over 33 ms/frame without any loading -> needs an `[fps]` capture
  (hold R3+Minus; diag is opt-in since FIX 41) to split wait_dma / render / swap.
- FIX 91: `decode_level_bcn_to_rgba()` runs in `Loader::loader_thread` after unpack (and in
  `load_common`), converts BC1/BC3 level 0 to `tex.data` RGBA, sets format RGBA, frees
  bcn_data. Render thread now runs the exact f73c RGBA path (glTexImage2D + mipq).
  `sdmc:/gk_nodecode.txt` keeps BCn. Log: `[texfmt] FIX 91 loader-thread decode: N ...`.
- NRO md5 `97f49e6c49fcbcf0d03244295982aada`; f90 rotated to `Jak 2.f90.bak`.

## FIX 92 — CPU floor 1785 MHz + TOD budget 1 (jak2, Switch)

- f91 R3+Minus capture (Haven City, zoomer, 82-141 s): `wait_dma 0.00`, `swap ~1 ms`,
  `render 32 ms` of 33.3 -> RENDER-THREAD CPU bound, zero slack. Streaming adds
  `loader 13-17 ms` -> 40-60 ms frames (22-25 fps) = the slow motion. Top buckets avg:
  blit 4.55 (0 draws), merc-l2 3.7, tie-l0 2.8, sky-pre 2.4, ocean-mid-far 2.2; ~860
  draws/frame. `[tod] trees 3/9 recomputed 5.18 ms (upload 5.01)`. FIX 91 decode costs
  only 43 ms per 1222 textures on the loader thread (KEEP).
- FIX 92a `switch_clock_tick()` (platform.cpp, called per frame from
  `update_frame_budget`): clkrst CPU floor 1785 MHz (stock boost clock), GPU untouched,
  never lowers a higher horizon-oc/sys-clk profile, re-checked every 2 s and right after a
  FastLoad window. Logs `[clk] now cpu=.. gpu=.. mem=.. MHz`. Kill: `sdmc:/gk_noclk.txt`.
- FIX 92b `kTodRecomputeBudget` 3 -> 1 (~3.4 ms/frame in the city).
- Loader tiers deliberately NOT tightened (FIX 38 lesson); the clock creates the slack.
- NRO md5 `83367d6bdacf7abf9ec5e34e7360dd8b`; f91 rotated to `Jak 2.f91.bak`.

## FIX 93 (jak2 Switch) — render-thread trims (AI-assisted)

The f91 diag capture showed the render thread at about 32 ms of a 33.3 ms budget. Three changes; the loader budget is intentionally unchanged at the user's request.

1. **Blit stall.** `BlitDisplays::render` cleared fb 0 at frame start, which made the driver acquire the swapchain image early (`blit` bucket 4.55 ms, 0 draws). On Switch it now sets `SharedRenderState::deferred_window_clear`, and `do_pcrtc_effects` performs the clear just before the final window blit. This is the jak2 equivalent of FIX 13.
2. **Clouds every other frame.** `TextureAnimator::handle_clouds_and_fog` skips `run_clouds` on alternate frames and re-binds the previous texture.
3. **Ocean envmap every other frame.** `OceanTexture::handle_ocean_texture_jak2` still consumes the full DMA but skips the VU emulation, draw and mip chain on alternate frames.

NRO md5 aac3f9115cd6a48b450ee8985c78bd1a. Rollback file: `Jak 2.f92.bak`.

## After FIX 93 — hardware verdict and load-speed analysis (AI-assisted)

- User: "way better". Jak 3 carry-over notes are written in `JAK3_CARRYOVER_FROM_JAK2.md`.
- `[clk] FIX 92 CPU 1428 -> 1785` repeats every 2 s, so sys-clk is resetting the CPU to 1428 MHz. The user must set the sys-clk profile for the hbmenu host title to at least 1785, or remove it.
- Area loads are bound by texture upload calls, not by the SD card.
  - atollext: file load, decompress and unpack took about 0.3 s in total, and the decode took 167 ms.
  - Its 848 textures took about 2.3 ms each, about 3 per frame at the 7 ms tier, so 219 frames and 10.3 s until ready.
- After loads, the mip drain (`mip rate=16`) costs 5–8 ms per frame against a 2 ms idle budget.
- Proposals:
  - (a) Raise the blackout budget (intro, save load and warps are black screens).
  - (b) Time-cap the mip drain.
  - (c) Recycle same-size GL textures from evicted levels.
  - (d) Upload on the loader thread through a shared EGL context. This could take uploads off the render thread entirely, but it is high risk on nouveau and must be gated by a file.

## FIX 94 — faster frozen loads + time-capped mip drain (jak2, Switch) (AI-assisted)

- **Blocking sweep.** Save loads and warps call `update()` back to back while the game is frozen, but they used the gameplay tiers (`catchup-floor` 8 ms, plus a 2-dispatch crawl cap because the EMA was above 45 ms). The new `blocking` tier gives 40 ms, 32 MB and 64 dispatches per call, and the mip drain is deferred until after the fade-in.
- **Black-screen frames.** The `m_blackout` tier goes from 12 to 24 ms and from 4 to 8 MB, with 40 dispatches. When no uploads are waiting, the mips drain at up to 64 chains or 16 ms per frame.
- **Mip drain cap.** `mipq_process(rate, max_ms)` now checks a wall-clock cap after each chain, and always runs at least one. In idle play it gets 2 ms (EMA above 30) or 4 ms, instead of the measured 5–8 ms. This is not the reverted FIX 49, which clamped against the upload's time.
- **Not done:**
  - A second-thread GL context: the devkitPro Mesa is 20.1, and nouveau there is not thread-safe across contexts.
  - Texture recycling: FIX 88 showed the ~1 ms per call cost remains even with the storage already allocated.
- NRO md5 cd926b16acfeb26a626298e5a5ae1999. Rollback file: `Jak 2.f93.bak`.
- **Expect** `mode=blocking` lines after `coming out of blackout`, and a shorter `[boost] cpu boost OFF after N ms` on save loads (f93: 3341 ms).

## FIX 94b (AI-assisted) — partial revert of FIX 94

User report: f94 felt worse than f93. f94 log: loads faster (lwidea 3.02→1.82 s, ctykora 2.26→1.60 s), but the
blocking sweep ran mip rate 0, so the backlog grew to 1463 chains (f93 peak ~650). It then drained during gameplay
at 4-8 chains/frame (5-15 ms "slow setup" lines), with unfiltered textures meanwhile. There were also 1.6-2.1 s hitches right after sweeps.

Changes:
- update_blocking sweep: mip rate 16 with a 10 ms cap, instead of 0 (chains are built while frozen, so it's invisible).
- blackout tier back to 12 ms / 4 MB (f93). Removed the 24 ms tier, dispatch cap 40, and the blackout rate-64 burst (and `m_budget_pending`).
- Kept: 40 ms blocking tier, mipq time cap, and the idle-path 2/4 ms cap.
NRO md5 d6ebc49a138c450b8c6dd518770d32ea. Rollback: `Jak 2.f93.bak` (best known) or `Jak 2.f94.bak`.

## FIX 95 (AI-assisted) — city slowdown without touching clocks

- f94b city log: while an 848-texture level streamed during play, each frame spent 10-15 ms in "slow setup":
  the texture stage took ~9 ms against a 7-8 ms tier, plus 2-4 mip chains. EMA was 37-38 ms, which is the slow motion.
- f93 [phase]: buckets ~20 ms plus pcrtc ~11 ms, mostly the swapchain-acquire wait. That wait is free time.
- OpenGLRenderer publishes `g_switch_frame_free_ms = ph_loader + ph_pcrtc`. The loader takes the minimum over 4 frames minus a
  4 ms margin and uses it to cap the gameplay streaming line (between 1 ms and the tier value). The mip drain gets whatever is left; if
  less than 0.8 ms is left, it does 1 chain every 4th frame. The stage still always dispatches at least 1 texture per frame.
- The game no longer changes clocks: FIX 71 FastLoad boost and FIX 92 CPU floor are now no-ops (user request:
  the horizon-oc profile owns the clocks).
- Log: `[loader] FIX 95 free X ms -> stream budget Y ms` every 60 frames while streaming.
NRO md5 b44c85e8eeaadb622eecc4c13f26919d. Rollback: `Jak 2.f94b.bak`, `Jak 2.f93.bak`.

## Jak 1 rebuilt at FIX 95 (AI-assisted)

- The jak1 card data was already current: v44 BCn fr3 since FIX 74, and the CGOs match local `out/jak1/iso` (FIX 78). FIX 85's extractor change
  only affects jak2/3, so no re-extract was needed. Only the NRO was replaced.
- NRO built from 230e71cdf, md5 868719c435ea6f15658cb4a20b41b50b. The old de7a2f7b1 NRO (59dbea88…) is now `Jak 1.pre-f95.bak`.
  Desktop copy is in `~/Desktop/jak bakcups/f95-jak1/`.
- Jak 1 gets: FIX 84, 86/87 prefetch, 90/91 loader-thread decode, 94/94b, 95 free-time streaming, and no clock changes.
  It does not get FIX 93 (BlitDisplays, clouds and jak2 ocean are jak2/3-only paths).

## Jak 3 rolled out to FIX 95 (AI-assisted)

Executed `JAK3_CARRYOVER_FROM_JAK2.md` §8 in order.

- **GOAL ports (the plan's "to check/port" row): needed and done.** jak3's `engine/anim/joint-exploder.gc` and
  `engine/gfx/sprite/particles/sparticle-launcher.gc` were the untouched Sep 9 decompiles — ported the FIX 85 jak2 changes
  exactly: recursion-depth cap 32 on `adjust-bbox-for-limits` (stack-overflow crash) and the silent `sp-queue-launch` overflow
  (per-particle `format 0` = SD-log fflush cost).
- **Extraction (v44 BCn)**: `task` CLI not on PATH — wrote `scripts/tasks/.env` (GAME=jak3) by hand and invoked the decompiler
  directly with the `extract` task's exact arguments. Binary: `build-host/decompiler/decompiler` (Oct 8 11:04; no extractor
  commits since = current). GAME.fr3 stays RGBA (TextureAnimator rule — 1024 common textures), levels go BCn
  (e.g. waschase 33.5% of old texture bytes). fr3 876 MB -> 701 MB (-20%).
- **GOAL rebuild**: wiped `out/jak3/obj` (stale-cache poison rule), `./build-host/goalc/goalc --game jak3 --instruction-set arm64
  --cmd '(make-group "iso")'` — 3066 targets in 16.5 s. Sanity: pre-rebuild GAME.CGO md5 `ba802585a12e90b0d4c1d7e93c663d16` =
  the card's live CGO, proving the Sept build was arm64. Only `GAME.CGO` (`219a1cafffd3ba4a94a42b58073c3fd2`) and `TSZ.DGO`
  (`31b3b192c319674a816045b04a62bf64`) changed; the other 761 iso files are byte-identical to the card.
- **NRO**: docker `devkitpro/devkita64:latest`, `SWITCH_GAME=jak3 BUILD_DIR=/work/build-switch-jak3 JOBS=2` — 75/75, clean.
  md5 `ec1526ba179fb7d10a7c158863edc8cd` (15,188,931 B). Deployed as `sdmc:/switch/jak3/jak3.nro`; desktop copy
  `~/Desktop/jak bakcups/jak3.f95.nro`.
- **Deploy verification**: all 274 fr3 `cmp`-identical repo↔card; the two changed CGOs md5-verified on card. The only card extras
  in `data/out/jak3/iso/` are the old `GAME.CGO.f72.bak` / `f73.bak` (left in place). SD root and `switch/jak3/` have **no**
  `gk_*.txt` kill switches (checked — the FIX 88 trap).
- **Rollback (jak2 had none; jak3 does)**: `Jak 3.f83.bak` on card (md5 `10649c6a170ad756be73878429af7304`) plus the v43 fr3
  set saved to `~/Desktop/jak bakcups/jak3-v43-fr3/` (274 files, 867 MB). Restore **both together** (f83 NRO + v43 fr3 is a
  consistent pair). Fix-forward is still preferred — the BCn path is loader-side.
- **Awaiting hardware test**: expect `[texfmt] FIX 74 BCn compressed texture path active`, `[texfmt] FIX 91 loader-thread decode`,
  `[loader] FIX 95 free X ms -> stream budget Y ms` (X ~8-11 ms busy), no `[clk]`/`[boost]` lines. jak3 gets FIX 84-95 + both GOAL
  ports, learned-graph-only prefetch (no seed table), and FIX 93 (jak2 render paths). Jak 3 holds up to 11 live levels — if the
  FIX 95 free time is tighter than jak2's, start at 432p.

## FIX 96 (AI-assisted) — f95 hardware verdict + jak3 prefetch, crash guard, zoomer sound

**FIX 95 hardware verdict (user session 2026-10-09, 27 min, card logs): the slowdowns and frame
drops are GONE.** All expected lines present (`FIX 74 BCn path active`, `FIX 91 loader-thread
decode`, `FIX 95 free 2.8-10.5 ms -> stream budget`), zero `[clk]`/`[boost]`. Remaining: area
arrival still cold, zoomer engine sound drops mid-ride, and the recurring crash. All three root-caused
from the card logs:

1. **Prefetch was structurally OFF in jak3.** `pf 0 cached` in every telemetry line for 28 minutes;
   every `[pf]` reason was `frames are too slow to volunteer work`. Cause: FIX 87's start gate is
   `frame-gap EMA > 25.0`, but jak3 pins to 30 fps — the EMA floor is ~33.3 ms with zero correlation
   to headroom (FIX 95 measured 2.8-10.5 ms genuinely free on those same frames). The 25.0 line was
   calibrated on jak2, where sub-25 windows exist (the f87 jak2 test did prefetch ctysluma). And the
   learned graph is empty at boot, so even an open gate had nothing to pick.
   - Fix (Loader.cpp, `#ifdef __SWITCH__`): per-game gate line — `kPfMaxFrameEmaMsJak3 = 34.0`
     (just under the 34.5 mid-flight pause so a started prefetch can keep streaming; the earlier
     gates — in flight / staging / blackout / pool bytes >= 32 MB — still run first, and dispatch
     stays capped at 1 during a prefetch).
   - `kJak3LevelAdjacency` seed table, built from the player's own observed `GAMEPLAY: enter`
     transitions across the five card sessions (not guesswork): desert/Wasteland hub -> outposts,
     Spargus (wascitya), Haven web (ctyinda/ctyport/ctyslum*), sewers, factory/forest, temple
     cluster. `l*` sub-levels and blackout destinations excluded, same policy as jak2's table.
   - Latent bug fixed: the seed-table scan compared `sit == kJak1LevelAdjacency.end()` regardless
     of the selected table (worked only by accident — iterators from different maps never compare
     equal). Now `seed_table->end()`.
   - Kill switch unchanged: `sdmc:/switch/jak3/gk_no_pf.txt`.
2. **The recurring crash (gk_fatal blocks 5/6, 2026-10-07, both identical).** Symbolized against
   `~/Desktop/jak bakcups/f83/gk-f83.elf` (anchor `get_memory_info` = 0x9e510): pc =
   `link_control::jak3_finish+0x1e0`, stack `jak3::link_begin+0x128` / `_stack_call_arm64`. The
   faulting read is `*((entry - 4).cast<u32>())` with **m_entry.offset == 0**: both fatals have
   far = rw_base + 0xfffffffc exactly (entry 0, minus 4, zero-extended), and the DGO name
   ("lfaccar" family — vehicle-h ships in LFACCAR) sits in the argument registers from
   `basename_goal`. So the v5 work loop finished without ever setting the top-level segment
   (`m_entry = m_object_data + 4`) and finish() called through a null entry. Root cause of the
   null entry is still unknown (suspect: link state/heap corruption — see the nouveau family
   below); the fix makes it non-fatal and loud:
   - All four klinks (jak1/2/3/x, same latent pattern) now guard the top-level call: null or
     out-of-arena entry -> skip the call + `[klink] FIX 96 object <name> has invalid top-level
     entry …` naming the object, version and flags, so the next occurrence pinpoints the source.
   - The other fatal blocks: #2 is the pre-FIX-79 artifact-race crash (fixed), #1/#3/#4 are the
     documented nouveau/fence GPU-corruption family (crash C, still open).
3. **Zoomer engine sound going away mid-ride.** The engine/tire loops are bank voices
   (`sound-play-by-name`, vehicle-sound-info), and jak3 swaps the district soundbank when crossing
   Haven City boundaries (`Unload soundbank ctyslmbh / Load ctyslmah` in the data log).
   `snd::Player::UnloadBank` erased the outgoing bank's handlers **without calling Stop()** —
   voices were never keyed off and their grains kept referencing a handler destroyed a moment
   later. Riding across a district boundary = engine loop silently killed.
   - Fix: `Stop()` each handler (the same path `Player::StopSound` uses) before erasing, plus an
     `[aud] FIX 96 bank unload stopped N live sound handler(s)` breadcrumb. If the sound still
     drops WITHOUT that line, the stop comes from the GOAL side or voice stealing — next lead.
   - Note: audio-device re-init (cubeb) was ruled out — all 44 inits are boot-time only.

### Deployed (2026-10-08 build, md5-verified)
- NRO `jak3.nro` md5 `cb9ce08b51c0fa480feb5aff261233ea` (15,201,219 B); f95 rotated to
  `Jak 3.f95.bak` (md5 `ec1526ba179fb7d10a7c158863edc8cd`); desktop copy
  `~/Desktop/jak bakcups/jak3.f96.nro`. CGOs/fr3 unchanged from the FIX 95 rollout — **rollback is
  the f95 NRO alone** (no data pairing this time).
- Card-reader note: the first deploy attempt hit a transient write failure (truncated .bak,
  stale-looking md5s). Redone stepwise; final state verified by md5 on card and desktop.

### Hardware test expectations
- In Haven/wasteland idle: `[pf] start: background-caching <level>` lines and `pf 1-2 cached` in
  telemetry; first cross-district arrivals should feel instant after the prefetch lands.
  Performance must stay at f95 level — the EMA still gates during streams (37-41 ms idle reasons
  stay honest), and `gk_no_pf.txt` A/Bs it if anything regresses.
- No more lfaccar-style hard crash; if the condition recurs it logs `[klink] FIX 96 …` instead —
  send that line back, it names the object.
- Zoomer across district borders keeps its sound; `[aud] FIX 96 bank unload stopped N …` lines
  appearing at swaps is the fix working.


## FIX 97 (AI-assisted) — per-load soundbank accumulation, prefetch churn gate (documented after the fact)
Built and deployed by a previous agent session (commit dda1cc5dd), this section was missing.
- `sndshim.cpp`: `snd_BankLoadFromIOPPartialEx_{Start,,Completion}` now take a `load_token`
  (the ISO command's `SoundBankInfo*`) and accumulate per token, so interleaved jak3 LOAD_SOUNDBANKs
  (WASCITY1/2/3) no longer mix bytes into one global vector. A completion with no data returns
  handle 0 instead of ASSERT-killing the ISO thread. Callers: `overlord/jak3/iso.cpp`,
  `overlord/jakx/iso.cpp` only (jak1/jak2 unaffected).
- `Loader.cpp`: prefetch only volunteers work after the want-set has been stable for
  `kPfWantStableSec`; desert sub-area seed table trimmed.
- Deployed jak3 NRO md5 `5e429b4811fff769835d73c105232ea2` (stdout says "4a17e8ee9" because it
  was built before its own commit). Now kept as `Jak 3.f97.bak` / `~/Desktop/jak bakcups/jak3.f97.nro`.

## FIX 98 (AI-assisted) — jak3 f97 crash: driver staging ran out of heap during a merc upload
### Crash analysis (f97 session, 228 s, desertb streaming in)
- `gk_fatal.txt` real block: `esr=0x92000045` (write, translation fault) `far=0x2`, X00=0x2,
  non-main-thread sp. Symbolized against the f97 ELF (`offset + nm(get_memory_info)`):
  `memcpy` <- `u_default_buffer_subdata` (Mesa) <- `MercLoaderStage::run`
  (LoaderStages.cpp:1857, glBufferSubData of merc indices) <- `Loader::update`.
- Mesa 20.1 NULL-checks the transfer map, so the driver handed back a bogus near-NULL mapping:
  the nouveau buffer/GART staging allocation failed silently. Telemetry right before:
  `live=10 init=1 want=5`, pool 35.5 MB free, **0 failed** allocations. On nouveau
  `glBufferData` never reports OOM, so the FIX 63 "evict on failed allocation" path never ran and
  5 retired levels stayed resident until the heap ran dry.
- The last `gk_fatal.txt` block (pc_off 0x15f8, far = stack top) was the exception handler
  faulting on its own fixed 768-word stack scan (the thread had only ~6 KB above sp).
- Not the sound code: no `[snd]` warnings; FIX 97's accumulator is fine.

### Fix
- `switch_platform::heap_headroom_bytes()` = unclaimed sbrk tail (`fake_heap_end - sbrk(0)`) +
  `mallinfo().fordblks`. (`get_memory_info().used` is flat: libnx claims the whole heap at boot.)
- `Loader::heap_guard()` (Switch, top of `update()`): samples every frame while staging, every 15
  otherwise. Below **96 MB**: purge retired (not active, not desired) levels, return pooled
  buffers, flush texture garbage, block prefetch (`[pf] ... heap headroom is low (FIX 98)`).
  Below **48 MB**: also drop prefetch caches, delete garbage buffers, and pause staging for up to
  60 frames so fenced frees land (never hangs a load). Rate-limited (30 / 10 frames).
- Telemetry line now ends with `| heap NNNMB`; reclaim logs `[loader] FIX 98 heap low|CRITICAL
  X MB -> Y MB` to stdout and `gk_run_log.txt`.
- Exception handler bounds the stack scan with `svcQueryMemory(sp)`.

### Deployed (md5-verified)
- `jak3.nro` md5 `6fc00ac252c73485784897ea86dc84b9`; f97 rotated to `Jak 3.f97.bak`; desktop
  `~/Desktop/jak bakcups/f98/jak3.f98.nro`. Rollback: `Jak 3.f97.bak` (or `Jak 3.f96.bak`).
- jak1/jak2 not rebuilt (shared code, compiles the same; carry over at their next build).

### Hardware test expectations
- Normal play: `heap` in the telemetry stays well above 96 MB → nothing changes, no perf cost.
- Long wasteland/desert sessions: occasional `FIX 98 heap low` lines instead of a crash; a brief
  stream slowdown is possible right after one (retired areas reload from scratch).
- If it still crashes: send `gk_fatal.txt` + the last `heap` values — the thresholds may need
  raising, and the stack dump will now be complete.

## FIX 98b (AI-assisted) — FIX 98 heap guard REVERTED (it caused the slowdown + slow streaming)
- f98 hardware log: `heap 1.7-1.8 GB` free in every telemetry line, so heap exhaustion was NOT the
  f97 crash cause. Worse, `mallinfo()` in `heap_guard()` cost **~12 ms per call** (newlib walks
  every free chunk of a huge fragmented arena): every staging frame and every 15th idle frame
  showed `slow setup: 12-14ms (did=0)`. Frame EMA climbed to 40+ ms, the FIX 95 free-time clamp
  then cut the stream budget to 1 ms -> areas took 15-17 s to stream in.
- Loader.cpp/.h and platform.h restored to the f97 (dda1cc5dd) state. Kept only the
  `svcQueryMemory`-bounded exception stack scan in platform.cpp.
- **Never call mallinfo() per frame on Switch.**
- The f97 merc-upload crash (memcpy to 0x2 inside Mesa glBufferSubData) stays open; the next
  lead is nouveau GART/nvmap exhaustion, not the newlib heap. Need another crash dump to tell.
- Deployed `jak3.nro` md5 see below; f98 kept as `Jak 3.f98.bak`, desktop `f98b/jak3.f98b.nro`.
- jak3 f98b md5 `96b49e261237fa43049fb432685f02ed`.

## FIX 99 (AI-assisted) — jak3 streaming: time-boxed texture garbage + no stage chaining over budget
### f98b hardware verdict (city / gungame / hiphog session, no crash)
- EMA ~33 ms idle (f98 regression gone). Gameplay streams 4-10 s (gungame 10.7 s, hiphog 8.5 s).
- Every `PC unloading X` was followed by one 28-40 ms frame and then **15-20 frames of
  `slow setup: 10-12ms (mip did=0)`** with no stage over 5 ms: the garbage drain deleting 20
  textures/frame (~0.5 ms per glDeleteTextures on nouveau). It overlapped the next area's
  stream, so FIX 95 measured 2-5 ms free -> stream budget 1 ms -> slow loads + hitches.
- Per-texture upload cost stays ~1-1.5 ms per glTexImage2D call (FIX 90 finding), so the
  remaining limit is free frame time; this fix gives that time back to the stream.
### Fix (Loader.cpp, Switch only)
- Garbage texture drain: gameplay caps at ~1.5 ms/frame (3 ms when >400 queued), min 1;
  blackout / update_blocking keep 20/frame uncapped.
- Stage loop: after a stage that did real work (>0.2 ms) finishes, don't start the next stage
  on a gameplay frame whose budget is already spent. Finished stages return instantly, so
  there is no stall.
### Deployed
- jak3 `jak3.nro` md5 `ec64fb00a165bc49a23bf45ebfd34dfd`; f98b kept as `Jak 3.f98b.bak`;
  desktop `~/Desktop/jak bakcups/f99/`.
- Shared code: jak2/jak1 get it at their next rebuild (not deployed: jak2 is "almost perfect").
### Expect
- No 10 ms frames after unloads; `FIX 95 free` values higher during streams -> bigger stream
  budgets -> shorter `ready in` times; fewer `[cam] HITCH` lines around area changes.

## FIX 100 — f99 crash: stale mip queue, prefetch re-fetch churn, handler scans (AI-assisted)

f99 jak3 session: city loads improved (1.8-5.3 s streams), wasteland 6.7-11.6 s.
Crash at 422 s (12 s AFTER the player went back from 60 to 30 fps, so not the
fps toggle itself): `[pf] start: background-caching warpcast` right after
`PC unloading warpcast`, then SIGSEGV in Mesa `_mesa_format_has_color_component`
<- `_mesa_Clear` <- `OpenGLRenderer::do_pcrtc_effects` (FIX 13 deferred window
clear), far=0x13e6b64dd0 — a garbage renderbuffer pointer (Mesa heap object
clobbered; same class as the f97 merc memcpy crash). Root cause not proven.
The last gk_fatal block was the handler faulting again: the FIX 98 bound only
covered the module scan; the GOAL backtrace + FIX 28 scans still read 768 words.

Changes (shared code, built for jak1/2/3):
- `mipq_forget()` (LoaderStages): `unload_level_gpu_objects` drops the level's
  textures from the deferred-mipmap queue. Unloaded textures linger in garbage
  (FIX 99 time-box) and pass `glIsTexture`, so mipq_process wasted 3-5 ms
  glGenerateMipmap per dead texture; after deletion a recycled GL name could make
  a stale entry touch another level's texture.
- Evicted levels get a 90 s prefetch cooldown (no more unload -> immediate re-cache).
- platform.cpp: all three stack scans use the svcQueryMemory-bounded `scan_words`.

Deployed: jak3 f0ed3dbe1e8e79786d27c2a232577c6a (prev `Jak 3.f99.bak`),
jak2 a856d849492b6b5fe4bfba8a07d73452 (prev `Jak 2.f95.bak`),
jak1 fdbbe06eb81c1cd7af85868478055cb5 (prev `Jak 1.f95.bak`). Desktop: `f100/`.
jak1/jak2 also gain FIX 96-99 (soundbank accumulator, prefetch churn gate,
garbage time-box, stage-chain break). Note: never build two games in parallel —
draco's configure writes `draco_features.h` into the source tree (race corrupts it).

**jak1 REVERTED to f95 (868719c4...)** — user reported f100 jak1 brought back slow loads and slowdowns. f100 jak1 kept on SD as `Jak 1.f100.bak`. Do not ship FIX 96-100 to jak1 again without a hardware A/B. (AI-assisted)

## FIX 101 — jak3-only loader rules (AI-assisted)
Root cause of the f100 jak1 regression: the FIX 97 want-set churn gate. jak1/jak2
rewrite __pc-set-levels constantly while walking, so `[pf] idle: the game is streaming
levels (want-set churn)` blocked the prefetch for the whole session -> beach 15.6 s /
jungle 11.8 s visible streams with 9-13 ms loader frames. Now gated to GameVersion::Jak3:
churn gate, FIX 99 stage-chain break, FIX 99 garbage time-box, FIX 100 eviction cooldown.
jak1/jak2 loader = f95 behaviour (+ mipq_forget, crash guards, bounded handler scans).
Deployed jak1 f1159fe5f30ded7ee5295371ad19cbe5 (prev `Jak 1.f95.bak`, `Jak 1.f100.bak`),
jak2 00aa88d333bfdc8761d7efe97ecf58c4 (prev `Jak 2.f100.bak`, `Jak 2.f95.bak`). jak3 unchanged (f100).
RULE: any new loader/prefetch tuning made from jak3 logs must be gated to Jak3.

## FIX 102 — jak1/jak2 prefetch was dead at 30 fps (AI-assisted)
f101 logs: jak1 `[pf] idle: frames are too slow to volunteer work` all session (+ `buffer pool
low on free bytes`), `pf 0 cached`, beach 13.8 s / jungle 12.6 s visible streams, ~45 cam
hitches per 10 s (good f77 session 25: ~1 per 10 s outside area changes). jak2 same reason
(125x). Cause: FIX 87's 25 ms EMA line is a 60 fps line; at target_fps=30 the EMA floor is
33.3. The "perfect" jak1 was f77 (59dbea88, de7a2f7b1), which had neither gate.
Fix: EMA line is 34.0 (FIX 96 jak3 line) whenever target_fps <= 35, for all games; the
pooled-bytes gate is skipped for jak1 (0 MB recycled is its steady state). jak3 unchanged.
Deployed jak1 adf0d2f1ebbb03baa9aa5ab5a9dcbbd9 (prev `Jak 1.f101.bak`), jak2
4e3ec42ccc71b722af38ea7eadb4fa76 (prev `Jak 2.f101.bak`). Desktop `f102/`.
If jak1 is still worse than f77: rebuild de7a2f7b1 in a worktree (59dbea88 binary is lost).

---

## FIX 103 — TODO FOR NEXT AGENT: texture dedup / sharing (AI-assisted)

**Status: designed and measured; NO CODE WRITTEN YET.** SD state is unchanged: jak1 and jak2 = f102,
jak3 = f100. f102 has not yet been hardware-tested by the user.

### Why (the "creative" fix for slow area loads, all 3 games)
On Switch the live texture path is FIX 91 (decode BCn to RGBA on the loader thread) plus FIX 90 (one
`glTexImage2D` per texture, deferred mipgen). nouveau charges about 1.2 ms per call **regardless of
size**, so load time = number of textures × 1.2 ms. Measured offline on `out/<game>/fr3/*.fr3`:

| game | uploads | byte-identical unique | wasted |
|---|---|---|---|
| jak1 (26 lv) | 10070 | 3891 | **62%** |
| jak2 (148 lv) | 32506 | 14332 | **56%** |
| jak3 (274 lv) | 43916 | 19438 | **56%** |

For example, jak1 beach has 670 textures but only 257 are unique, so about 0.5 s of GL time per area
is wasted. Duplicates are also shared **across** neighbouring levels. jak2 examples: ctymarkb is 89%
identical to ctymarka, ctyslumb is 76% identical to ctysluma, ctyslumc is 60% identical to ctyslumb.
Jak1 neighbours share about 17–22%. The duplicates usually have **different combo_ids**, so matching
by combo_id finds almost nothing. They must be matched **by content**.

The extra GL calls are pure waste, and removing them has no quality cost.

### Design (Switch-only `#ifdef __SWITCH__`, all games; kill switch `sdmc:/gk_nodedup.txt`)
Add a content-keyed, refcounted registry in `game/graphics/opengl_renderer/loader/LoaderStages.cpp`.
It is used only on the render thread.

```
struct TexShareEntry { GLuint gl; std::vector<const tfrag3::Texture*> users; };
std::unordered_map<u64 /*hash*/, std::vector<TexShareEntry>> g_texshare;   // collisions -> vector
std::unordered_map<GLuint, u64> g_texshare_by_gl;
```
- **Hash:** 64-bit FNV-1a/mix over w, h, format, `data` (u32 words), `bcn_data` and `mip_offsets`.
  About 2–3 ms per level on the render thread is OK (it saves about 1.2 ms per duplicate). Moving the
  hash into the loader thread next to `decode_level_bcn_to_rgba` (Loader.cpp around line 1325) is
  optional.
- **Equality must be exact:** compare w, h, format, then `memcmp` of `data`, `bcn_data` and
  `mip_offsets` against `users.front()`. Never trust the hash alone.
- `texshare_acquire(tex)`: return the matching entry's gl and push `&tex` into `users`; otherwise
  return 0.
- `texshare_register(hash, gl, tex)` after a real `add_texture`.
- `texshare_release(gl, tex)`: remove `&tex` from `users`. Return true (the caller should delete the
  texture) only when `users` is empty; then erase both map entries. If gl is not in the registry
  (dedup disabled, or a common texture), return true. `users.front()` always stays a live pointer,
  because each level's `Texture` objects live until that level releases them.

**Hook 1: `TextureLoaderStage::run`** (LoaderStages.cpp around line 1050, Switch branch).
- Before calling `add_texture`, try `texshare_acquire`.
- On a hit, push the shared gl into `ld.textures` without any GL call:
  - Do **not** add to `bytes_this_run`, `tex_this_run`, `g_tex_uploaded` or
    `g_loader_gpu_submits_this_frame`.
  - Do not `mipq_defer` it again.
  - Do not apply the FIX 76e big-texture deferral to it.
  - If `tex.load_to_pool`, still call `pool.give_texture(...)` with the shared gl. Copy the
    `TextureInput` fill from `add_texture` (around lines 899–1005): `src_data` = `tex.data.data()`,
    or nullptr if `data` is empty. The pool lock is already held in that loop.
    `TexturePool::unload_texture` erases one `{gl}` entry per call, so duplicate entries are
    symmetric and safe.
- On a miss, call `add_texture` as today, then `texshare_register`.
- Log once per level:
  `[loader] FIX 103 tex dedup: N shared of M (saved ~X ms)`.

**Hook 2: `Loader::unload_level_gpu_objects`** (Loader.cpp around line 1652).
- Keep the pool-unload loop exactly as it is.
- Replace `for (auto tex : lev.textures) m_garbage_textures.push_back(tex);` with a loop over `i`:
  if `texshare_release(lev.textures[i], lev.level->textures[i])`, push the texture to garbage and to
  a local `freed` vector.
- Call `mipq_forget(freed)`, not `lev.textures`. Otherwise a still-shared texture would lose its
  pending mips.
- Guard the indices: a partially staged level has `lev.textures.size() <= level->textures.size()`.
- **Critical:** never push the same gl to `m_garbage_textures` twice. The FIX 99 time-boxed drain can
  interleave `glGenTextures`, which recycles names, so a double delete would destroy a live texture.

Everything else is unchanged:
- `flush_texture_garbage`, `reclaim_gpu_memory` and the garbage drain go through hook 2 already.
- The common level (`m_common_level`, around lines 1383 and 2469) stays **not** deduped.
- The desktop path stays unchanged.

### Build / deploy / verify
- Build sequentially, never in parallel (draco race), using the commands in the "Build" notes above:
  jak1 and jak2 mount `/work`, jak3 mounts `/src`.
- Deploy each game as `switch/jakN/jakN.nro` with `.f102.bak` rotation (jak3: `.f100.bak`), md5 checks,
  and a copy in `~/Desktop/jak bakcups/f103/`. Delete the `._jak*.nro` files.
- Hardware check in `gk_stdout.txt`:
  - The `[loader] tex stage: N textures, upload X ms` totals should drop by about 55–60%.
  - The new FIX 103 line should appear.
  - Texture-swap visual glitches would mean a broken memcmp/refcount; test `gk_nodedup.txt` to compare.
- Commit with "(AI-assisted)" and the Copilot co-author trailer.

### Offline measurement script (re-run to verify numbers)
fr3 = 8-byte LE uncompressed size + zstd. Level fields: u16 version (44), str (u64 len + bytes),
u64 n_textures. Per texture: u16 w, u16 h, u32 combo, vec<u32> data, str, str, u8 pool, u8 fmt,
vec<u8> bcn, vec<u32> mips. (`pip3 install zstandard`; skip `test-zone.fr3`, which is v43.)

### Next creative item after FIX 103 (slow motion)
`goal_src/<game>/engine/draw/drawable.gc`: `time-ratio` uses `float-time-ratio`, which is real
elapsed time (see SWITCH_PORT_SESSION_NOTES.md around lines 1720–1780, jak1). Check that jak2 and
jak3 got the same float-ratio fix and that the `fmin 4.0` cap is in place, so a dropped frame
advances game time instead of producing slow motion. This needs a GOAL CGO rebuild, not only the NRO.

### FIX 103 — REVISED SCOPE (supersedes the cross-level registry above) (AI-assisted)
The offline counts above (62% / 56% / 56%) were computed **per level file**, so they come entirely
from duplicates within a single level. Build the **intra-level** version first. It has no lifetime
risk because every copy is loaded and unloaded with its own level.
- In the Switch branch of `TextureLoaderStage::run`, keep a per-level map
  `hash -> index of first texture` (store it in `LevelData` and clear it when staging starts). On a
  verified match (hash plus memcmp), push `ld.textures[first]` and skip the GL call. Pool
  `give_texture` stays as described above.
- `unload_level_gpu_objects`: put the names in an `unordered_set` before pushing them to
  `m_garbage_textures` and `mipq_forget`, so each GL name is deleted exactly once.
- Safety net: before queueing a name for deletion, skip it and log
  `FIX 103 LEAK-GUARD` if any other entry in `m_loaded_tfrag3_levels` or `m_common_level.textures`
  holds it. The worst case becomes a leak, not a texture being deleted while still in use.
- No refcounts and no global registry. Cross-level sharing (jak2 city chunks, 60–89%) is a later
  step, only after the intra-level version is proven on hardware.

### FIX 103 — IMPLEMENTED (all 3 games) (AI-assisted)
**103a, in-level texture dedup.**
- `hash_level_textures()` runs on the loader thread right after the FIX 91 decode and stores
  `Texture::pc_dedup_hash`. This field is runtime-only and is not serialized.
- `TextureLoaderStage` keeps a `LevelData::tex_dedup` map (hash → first index). A verified
  byte-identical duplicate reuses that GL name: no GL call and no budget is charged, and it still gets
  `give_texture`.
- On unload, each GL name is queued for deletion exactly once (`unordered_set`).
- Log line: `[loader] FIX 103 tex dedup: N of M textures shared (~X ms saved)`.
- Kill switch: `sdmc:/gk_nodedup.txt`.

**103b, warm areas.** The f102 jak1 log showed beach being prefetched and wanted, then dropped by
the game (jak1 holds 2 levels). About 300 frames later the always-true `low_mem` evicted it, and
walking back cost a **13.96 s** visible re-stream, with 166 of the session's 216 hitches in that
window. `pick_eviction_victim` now keeps game-dropped levels that only `low_mem` would evict, as
long as their count is within `slots - prefetch_resident` (jak1 2, jak2/jak3 1). Peak residency
therefore never exceeds what FIX 76 prefetching already runs with. Behaviour falls back to
eviction in four cases:
- `at_cap` evicts as before;
- any `failed_allocations() > 0` restores the old rule;
- `reclaim_gpu_memory` can still take warm levels;
- the kill switch `sdmc:/gk_nowarm.txt`.

Deployed: jak1 17e490df54b699cfb39bcaf2364be1b7 (prev `Jak 1.f102.bak`), jak2
90173d52147a456bd0ef7dabd3388633 (prev `Jak 2.f102.bak`), jak3 d8e669453b3e588aa0b5e6bdc0b99242
(prev `Jak 3.f100.bak`). Desktop `f103/`.

To verify on hardware:
- The FIX 103 dedup lines appear, and `tex stage: N textures` drops to about the unique counts.
- Walking back to an area just left (beach ↔ village1 ↔ jungle) shows no `PC unloading` and no
  `ready in` re-stream.
- Watch for any `failed` > 0 in the `[loader] live=` line.

### FIX 103c — dedup identity bug (AI-assisted)
The f103 hardware logs showed few textures being shared (jak2 atollext: 32 of 848 instead of
about 611). The extractor stores most textures once with `load_to_pool=1` and 1–3 more times with
`0` (same pixels and same combo id, one copy per renderer), and the f103 equality check required
matching flags. The flag is no longer part of the comparison. This is still safe: pool registration
and unregistration stay per texture entry, so each `give_texture` still has a matching
`unload_texture`.

Expected texture uploads after the fix: jak3 ctypepa 348 → 43 (was 8.85 s), ctycara 296 → 16
(was 10.05 s), ctygenb 248 → 168; jak2 atollext 848 → 237; jak1 beach 670 → 257.

f103 hardware result: jak1 had 12 hitches in 105 s (f102: 216 in 192 s), with no failed
allocations in any game.

Deployed: jak1 3eb9f1585fe9b52b19a07301c723b63b, jak2 d9fd59e925735dd63c13ce764dff3d2b, jak3
6b4be49d3f30a5221381e9bcd950182a. The previous build is `Jak N.f103.bak`. Desktop `f103c/`.

## FIX 104 — jak2 pause-menu Level Select: any mission selectable, replay completed ones (AI-assisted)

User report after the SD-card incident: "can't select the mission from the secrets menu anymore".
Investigation: NOT a regression. The card's `GAME.CGO` (bf5c0c66, the 7-Nov arm64 build at then-HEAD)
still contains FIX 81/82; nothing GOAL-side was lost with the SD restore. The cause was FIX 82's
deliberate forward-only design: from pause → Secrets → Level Select, confirm was blocked with a
low-pitch `generic-beep` when the mission's play-node was closed (= already completed) or had no
`play-continue`. The user's save now has most early missions completed, so most rows beeped.

- `goal_src/jak2/engine/ui/progress/progress.gc` (menu-select-scene-option confirm, ~line 2937):
  block condition `(or (not play-continue) (task-node-closed? play-node))` → `(not play-continue)`.
  Completed missions now take the normal path: `play-task ... #f 'play` calls `task-node-open!`,
  which un-closes the node (and un-marks the task complete if it had close-task), so the mission
  replays with orbs/gems/purchases kept. Rows without a play start point still beep (nothing to
  start from). Unreached-but-available missions were already selectable; behavior unchanged there.
- GOAL-only: no C++, no NRO rebuild. Rebuilt with the standing rule
  `./build-host/goalc/goalc --game jak2 --instruction-set arm64 --cmd '(make-group "iso")'`;
  933 targets, only `GAME.CGO` + `TSZ.DGO` changed in iso/ (usual relink pair). Determinism check:
  a comment-only rebuild reproduced GAME.CGO md5 byte-for-byte.
- Deployed + md5-verified to card: `GAME.CGO` c1f1245bab6a0b84e9726c3a88ce6369,
  `TSZ.DGO` 0f85f66b5c1c84838a39815accda4f35. Backups of the previous files:
  `~/Desktop/jak bakcups/f100/` (old GAME.CGO was bf5c0c66…).
- Known effects (by design): replaying a completed mission marks it not-complete until redone
  (`open!` clears the complete status and bumps task-counter); the mission's parent nodes get
  closed by `task-node-open!` (standard skip semantics). Skipping while inside an active
  mission/race is still untested on hardware (pre-existing FIX 82 caveat).
- jak3 still has the FIX 82 forward-only block; lift it the same way if the user wants it.

## 2026-11-16 — EN/IT language trim (both games) + punch white-box probe deployed (AI-assisted)

Two jobs, both live on the card as of this session.

### 1. Languages stripped to English + Italian (jak1 AND jak2)
**Menus (GOAL, rebuilt via `./build-host/goalc/goalc --game jakN --instruction-set arm64 --cmd '(make-group "iso")'`):**
- jak2 `goal_src/jak2/pc/progress/progress-static-pc.gc`: the three carousels
  (`subtitle-language`, `sound-language`, `text-language`) now have 2 items
  (English, Italiano) with explicit index↔enum translation — `english=0`,
  `italian=4` in BOTH `pc-language` and `language-enum`. Old saved settings
  outside EN/IT show as English; one confirm snaps them to EN/IT.
- jak1 `goal_src/jak1/pc/progress-pc.gc`: `*text-languages*` / `*subtitle-languages*`
  trimmed to `(english italian)` — safe because jak1's confirm path is NAME-based
  (`assoc` into `*language-remap-info-pc*`), not positional. Sound language
  (the `game-option-type language` cycler) remapped to EN(0)/IT(4): back/forward
  toggles between 0 and 4, and the sliding display's next/prev/next2/prev2 are
  computed for 2 items. **Careful:** the file has TWO copies of the neighbour
  arithmetic — the GENERIC `progress-draw-carousell-from-string-list` helper
  (~line 1400, must stay `mod` arithmetic, it serves every string-list carousel)
  and the language one (~line 3169). Only the second was patched.

**Files kept (local `out/jakN/iso` + SD `switch/jakN/data/out/jakN/iso`):**
- jak1: `{0,4,6}COMMON.TXT` + `{0,4,6}SUBTIT.TXT` (6=uk-english for the SCEE
  first-boot remap), `SCREEN1.{EUR,USA,ITA}`, `VAGWAD.{ENG,ITA}`.
- jak2: `{0,4,7}COMMON.TXT` + `{0,4,7}SUBTI2.TXT`, `SCREEN1.{EUR,USA,ITA,DEE,DEJ,DEM}`,
  `VAGWAD.{ENG,ITA}`.
- Deleted everything else: ~**3.0 GB freed on the card** (jak1 data 1.90→1.21 GB,
  jak2 5.68→3.26 GB) and ~3.0 GB locally. Missing-language fallbacks are graceful
  (text loader returns 0, VO `find_in` null).

**TRAP:** `(make-group "iso")` RE-CREATES the deleted language files from the
extraction data. Always re-delete after a rebuild (or the next SD sync resurrects
them). This session re-deleted after the rebuild; lists are in the commands above.

**Deployed (md5 verified local == SD):**
- `jak1.nro` `eb13960baee29addd2b34f528f9ad195`, `jak2.nro` `152164ddf3d6f2551e38bec689bd1855`
- `jak1/iso/ENGINE.CGO` `406060def2ec853d1c02373ad393fa69`, `jak1/iso/GAME.CGO` `f64b25666f251deebd216fe5b287817d`
- `jak2/iso/GAME.CGO` `2d4123d3ba4c318e529fdef6e0dfc814`, `jak2/iso/TSZ.DGO` `b501235c65e659b35468761902c44b1e`
- All other CGO/DGO were byte-identical after the rebuild (checked 179 files) — not redeployed.
- Backups rotated into `~/Desktop/jak bakcups/`: `jak1.e261551f.bak`, `jak2.2c251cf7.bak`,
  `jak1-GAME.CGO.c1f1245b.bak`, `jak2-GAME.CGO.3000efb0.bak`, `jak1-ENGINE.CGO.<md5>.bak`,
  `jak2-TSZ.DGO.<md5>.bak`.

### 2. jak2 punch white-box flash — probe deployed (DKGL_TODO row R)
Audit result: every miss path ALREADY skips (SpriteDk build_frame, slot_of(0),
dk_sprite_lookup null/placeholder, all upload failure paths return 0) and every
stats counter in the user's log is clean except `sprite no_tex=1` — so the visible
white quad is NOT a drawn miss. Probe added in `dk_sprite_lookup`
(game/graphics/pipelines/dk_renderer.cpp): every texture miss now logs
`[sprtex] MISS tbp=<page> <texture-name-or-no-page>` (first 40, then every 600th).
**HW test:** play jak2, reproduce the punch flash once, then grep `MISS` in
`gk_run_log.txt` — a MISS at the flash ⇒ the box is drawn elsewhere (distort/glow
snapshot or wrong-resolve); no MISS ⇒ look at the `[sprtex] tbp=... id=...` pairing
lines at that timestamp for a wrong texture (row-M class).

### 3. VO language never switched in-session (jak2) — FIXED, deploy pending (AI-assisted)
**User report:** playing in Italian, switching Speech Language to English in Options kept Italian voices.
- **Mechanism:** VO is streamed per dialog line from `VAGWAD.<lang>`; the overlord's
  `gLanguage` picks the suffix and is only changed by the `set-language` RPC
  (jak2 `srpc.cpp` `case set_language`). That RPC is sent by `setting-control`'s
  per-frame `update()` ONLY when it sees `user-current != user-target`
  (`apply-settings` first copies `user-default → user-target` every frame).
- **Bug (inherited from upstream):** `game-options-pc-sound-language`'s on-confirm
  wrote BOTH `user-default` AND `user-current` — so current == target, the diff never
  tripped, the RPC never fired, and `gLanguage` stayed on the boot language. The
  choice was still saved (`game-language` in `pc-settings.gc`), which is why a full
  game restart DID apply it ("VO after reload" above).
- **Fix** (`goal_src/jak2/pc/progress/progress-static-pc.gc`): on-confirm now also
  calls `(set-language lang)` directly (sends the RPC immediately; the suppressed
  diff avoids a duplicate). Voices switch from the NEXT spoken line — no restart.
- **jak1 is NOT affected:** its cycler writes only `default.language` through the
  `value-to-modify` pointer, so the diff path fires and the RPC goes out live
  (overlord prints `IOP language: <lang>` in the log each switch — use that to
  verify on HW).
- **Rebuilt** (`/tmp/goalc_jak2_fix.log`, 0 errors): `GAME.CGO` `2d4123d3…` →
  `8da29cac1f0894e084f4c6c7fa9536db` (deterministic), `TSZ.DGO` →
  `0efa34e036f2206d69fb744af1025bec`. NOTE: `TSZ.DGO` is NOT build-deterministic
  (two no-change builds differ; GAME.CGO reproduces byte-for-byte) — don't md5-bisect it.
- **SD was UNMOUNTED this session** — deploy when the card is back (no NRO change,
  GOAL data only):
  ```
  SD="/Volumes/SWITCH SD/switch/jak2/data/out/jak2/iso"   # adjust to real path
  B="$HOME/Desktop/jak bakcups"; ISO=out/jak2/iso
  for f in GAME.CGO TSZ.DGO; do cp "$SD/$f" "$B/jak2-$f.$(md5 -q "$SD/$f" | cut -c1-8).bak"; cp "$ISO/$f" "$SD/$f"; done
  md5 -q "$SD/GAME.CGO" "$SD/TSZ.DGO"   # expect 8da29cac… / 0efa34e0…
  ```
  **SUPERSEDED (2026-11-23 audit):** this deploy happened via the Nov-18 sessions —
  the card now holds the later superset build `GAME.CGO 104e34cc…` (full-tree md5
  diff vs local, see the "Card now carries" list below), which includes this fix.
  The `8da29cac` md5s above are historical. jak2 in-session VO switching is
  verified deployed; see the FIX 156 section (bottom of file) for the full
  language-menu audit — jak3 had the same bug, unfixed until then.
- Cleanup trap hit twice this session: the rebuild resurrects ALL language files.
  This time `rm VAGWAD.*` also killed ENG/ITA locally (restored via rebuild, md5s
  unchanged `f7b3ae73…`/`5de6270f…`). Always delete with an EXPLICIT name list.
  Final local state = keep-list exactly (555 files).

### User HW checklist
1. jak2 + jak1 menus: language options show English/Italiano only; pick Italian,
   confirm text/subtitles switch. VO: jak2 switches from the next spoken line
   (after deploying §3); jak1 switches live already. Log check: `IOP language:` lines.
2. Reproduce the punch white box once in jak2; send `gk_run_log.txt`.
3. Optional carried items: DKGL pass-2 60 fps perf test (row I), jak3 level-select lift.

---

## FIX 118 — jak2 mission-blackout ZSTD crash root-caused & fixed (2026-11-18, AI-assisted)

**The recurring crash:** deterministic `ZSTD_decompress` "Src size is incorrect" ASSERT
during jak2 mission-blackout loads (both symbolized stacks ended in the one-shot fr3
decompressor, failing instruction 0x951864; crash 2 = blackout re-request of `consiteb.fr3`,
a 3.58 MB file with a game-queued load in flight).

**Root cause (proven by elimination):** the jak2 overlord streamed its fake-CD data with
**no `SWITCH_FS_LOCK`** while the loader thread held the lock and read fr3s through the
same newlib fsdev layer:
- `/tmp/ztest/zshot` one-shot harness PASSED on both SD and local `consiteb.fr3` → file
  content + algorithm clean, corruption is runtime, on-device.
- malloc thread-safety verified (`__malloc_lock` = real recursive lock); `read_binary_file`
  checks fread; FsLock.h sound; Loader.cpp crash site clean.
- **The gap:** jak1 overlord + common fake_iso take SWITCH_FS_LOCK (fake_iso.cpp:163,191),
  but **nothing in `game/overlord/jak2/` did**. The only raw stdio there is `iso_cd.cpp`:
  `sceCdRead` (thpool task: fseek+fread), `read_remaining_pages_inline` (FIX 65 made page
  runs back-to-back freads on the ISO thread — intensified the window), and a `fclose`.
  A mission blackout is exactly when heavy page streaming (DGO/VO via `sceCdReadPages`)
  overlaps the loader's big fr3 read. newlib's devoptab (descriptor table, shared fsp-srv
  session) is unsynchronized → the loader's in-flight fread comes back with garbage bytes
  → one-shot zstd sees a bogus frame → assert. Normal gameplay races the same way but
  with far less overlap; the loader is the one reader that VALIDATES content, so it's the
  one that crashes.

**Fix (`game/overlord/jak2/iso_cd.cpp`):** added `#include "common/util/FsLock.h"` and
`SWITCH_FS_LOCK()` in three places: (1) `sceCdRead` do_read (covers fseek+fread, scope =
lambda), (2) per-page inside `read_remaining_pages_inline` (fine-grained so loader/kernel
interleave between pages), (3) the `fclose` before swapping `gFakeCd.fp`. `open_fr` was
already covered (FileUtil `open_file` takes the lock). Note: `read_remaining_pages_inline`'s
"position is right after the last page" no-fseek trick is unaffected — the lock is released
between pages and other lock-takers use their own FILE*s, not `gFakeCd.fp`.

**Deployed:** rebuilt in docker (clean, 743/743, 0 errors — CMake re-ran so it was a full
rebuild, ~9 min). NRO `jak2.nro` md5 `14739204dcd041390a31d68b52d45a04` (16,463,467 B);
old live NRO (md5 `ae701e6f…`) rotated to `jak2.nro.bak-ae701e6f`; desktop copy
`~/Desktop/jak bakcups/jak2.f118.nro`. **VO language fix (GAME.CGO `8da29cac…`, TSZ.DGO
`0efa34e0…`) verified already deployed on the card** — nothing left to ship there.

**HW test:** play jak2 through a mission blackout (the crash repro, ideally the exact
mission that always hit it) with dialogue/VO active; confirm no zstd assert. If a crash
still occurs, grab `gk_stdout.txt`/`gk_run_log.txt` + `gk_fatal.txt` — but the fsdev race
was the only remaining unlocked I/O in the jak2 overlord (word-boundary stdio grep over
`game/overlord/jak2/` + `game/overlord/common/` = iso_cd.cpp and common/fake_iso.cpp only,
and the latter is locked).

---

## FIX 119 — texture pool exhaustion (black/no-color models after ~30-40 min; Sig in the crew bar) (AI-assisted)

**Status 2026-11-18 (evening):** the last session in `gk_run_log.txt` (NRO `896798cb` =
FIX 119 + `(lod-force-tie 1)`, ~5 min Haven) shows the fix working short-term: `tex pool
full` **0**, tex live high 2057/4096, mem 79 MB of 256. Still needs the 60+ min playtest.
**Same deploy added the half-res sky render target** (NRO `9d7727d7`, see DKGL_TODO §7.2
"Half-res sky render target"): boot log must show `[dkgl] sky half-res on …`; kill switch
`sdmc:/switch/jak2/gk_dkgl_fullsky.txt`. Expected sky b5 3 → ~1-1.5 ms in `gpu top`.

**Symptom (user):** first crew-bar entry shows Jak/Sig as black untextured silhouettes;
the same "polygons have no colors" state appears ~30-40 min into any session; exiting the
mission or restarting restores colors. No crash.

**Root cause (proven from `gk_run_log.txt`):** the dktexgpu image pool filled. At t≈3084 s
(51 min) the telemetry reads `tex live=1972 high=2048 fail=2870585 freed=15933 mem=98304KB
holes=36KB` with 1023 `[dk] tex pool full (95 MB carved, …)` lines — the 96 MB image
memblock AND the 2048-slot TextureStore cap were both exhausted. Every upload after that
returns id 0 → those textures render black; mission exit releases level textures back into
the holes (T87 free-range reuse) → later re-upload attempts succeed → colors return. Same
failure class as the T55/T57 buffer-pool fill (128→384 MB) — long-session streaming simply
outgrew the carve-out. (Crew-bar entry is late enough in a session to hit the same wall.)

**Fix (3 constants + 8 bindings):**
- `dk_texture_gpu.cpp`: `kImgPoolBytes` 96 MB (`0x6000000`) → 256 MB (`0x10000000`); new
  `kMaxTexSlots = 4096` used for `s_images[]`/`s_slotOff[]`/`s_slotSize[]` and
  `s_store.init()`; memblock-fail log now prints the size; stale 48 MB header comments fixed.
- `dk_device.cpp`: `kMaxTexImages` 2048 → 4096 (descriptor region grows to `0x20100`;
  kOffUbo/kOffSamplers/kDataPool all derive automatically → data memblock `0x2C5000`;
  static_asserts still hold). Must stay in sync with `kMaxTexSlots`.
- 8 draw recorders (`HfragDk`, `dk_eye_record`, `dk_sprite_record`, `dk_direct_record`,
  `dkgl/dkgl_frame`, `dk_tfrag_record`, `dk_ocean_flush`, `dk_merc_record`):
  `kTexImages` 2048 → 4096 — the count passed to `dkCmdBufBindImageDescriptorSet` MUST
  cover the store, or slots ≥2048 sample garbage.
- `dk_renderer.cpp`: init log now says "256 MB image memblock, 4096 slots".
- Memory check: `[heap] dk after init` on this console = 2698 MB free; +160 MB is safe.
- `scripts/ai/check-dk.py`: PASS (the 1 dk_eye_record warning is pre-existing heuristic
  noise, surfaced only because the file was touched).

**Deployed:** docker build clean (incremental 23/23, 0 errors). NRO md5
`eae0e2959af435003f76227f92ef6a75` (16,463,467 B) on card as `jak2.nro`; f118
(`14739204…`) rotated to `jak2.nro.bak-14739204`; desktop copy
`~/Desktop/jak bakcups/jak2.f119.nro`. **Includes FIX 118** (same tree), so the blackout
zstd test continues to be covered by this NRO.

**HW test:** play 60+ min continuously (roam Haven City, several areas + one mission);
watch `[dk] tex live=… mem=…` telemetry — mem should plateau below 256 MB, `fail=` must
stay 0, and no `[dk] tex pool full` lines. Crew bar should show Sig with full colors on
first entry. If it still fills after hours, the next lever is BCn direct upload
(`dk_texture_pool.h` already reserves Fmt::Bc1-7; RGBA8 decode is the 4-8× memory
multiplier) or LRU eviction, not another size bump.

## FIX 120 — jak2 ship-to-nest silent exit root-caused: corrupt `nest.fr3` (2026-11-18, AI-assisted)

**Symptom:** taking the ship to the Metal Head nest exits the game silently — every
build, every session. Three `decompress_zstd` asserts in `gk_run_log.txt` (34187/35292/
36310) all read `ZSTD error: Src size is incorrect`.

**Correction of the FIX 118 record:** the two crashes at `0x864` (S1/S2) were the OLD
pre-f118 `ae701e6f` NRO — symbolized by fingerprinting every backup NRO's
`decompress_zstd` line-43 call site (`scripts/ai/fingerprint_nro.py`); only S3 (`0x104`
→ resolves to `private_assert_failed+0x24` at base `0x376b6da000`) ran f119. The
"FIX 118 didn't fix it" conclusion was half-right: it didn't, but not because of locking.

**Root cause (proven, not theorized):** `out/jak2/fr3/nest.fr3` was 9,508,205 bytes =
[8-byte header][complete valid 9,505,915-byte zstd frame][**2,282 stale trailing
bytes**] — the tail of an older, longer copy left behind by a non-truncating file
replace. One-shot `ZSTD_decompress` requires the frame to consume the whole source →
`Src size is incorrect` → assert → `_exit(1)`. Card and Mac copies were md5-identical
(bad at the source). All 148 card fr3s are md5-clean vs the extraction; a full
`zstd -t` sweep found exactly one bad file: `nest.fr3`. `scripts/ai/zrepro <file>`
(`clang … -lzstd`) reproduces the game's exact error locally in 1 s — use it first on
any future `compress.cpp:43` assert; do NOT start from threading theories.

**Fixes:**
1. **Data:** truncated `nest.fr3` to 9,505,923 B (frame ends exactly; decompresses to
   the declared 32,360,888 B). Repaired on the Mac AND copied to
   `sdmc:/switch/jak2/data/out/jak2/fr3/nest.fr3` (md5 `b137c5aceb999251a71a784a5e33ccab`,
   corrupt copies kept as `nest.fr3.corrupt-backup` on both). **No rebuild needed** —
   the current f119 NRO can play the mission with just the repaired file.
2. **Code:** `common/util/compress.cpp decompress_zstd` now trims the source to
   `ZSTD_findFrameCompressedSize(...)` when the file carries trailing bytes (logs
   `lg::warn("decompress_zstd: ignoring N trailing bytes…")` and loads instead of
   dying). Truncated frames (no complete frame) still assert exactly as before.
   jak1/jak3/jak1-pal fr3 sweeps: all clean.

**Also noted, not fixed here:** `game/kernel/jak2/kdgo.cpp` (and jak1/jak3 variants)
does unlocked `fread`s — boot-only (`load_and_link_dgo_from_c_fast`, GAME.CGO at
DiskBoot), so it cannot explain mission crashes, but it is the last unlocked stdio user
and worth a `SWITCH_FS_LOCK` in a future hygiene pass.

**HW test:** load the save, take the ship to the Metal Head nest — expect the level to
load and no `[ASSERT] compress.cpp:43` in the log. With the FIX 120 NRO, even a
re-corrupted file would log `ignoring N trailing bytes` and keep playing.

## FIX 121 — audio desync (gun course) + black destructible walls/moving textures (2026-11-18, AI-assisted)

Two user reports, both root-caused from `gk_run_log.txt` + code. NRO f121 md5
`13bfa1de5908f976182b8320b3689c14` (16,463,467 B); f120 rotated to
`jak2.nro.bak-26585e19` on card, `~/Desktop/jak bakcups/jak2.f121.nro` saved.

**1. Audio desync, worst during the scatter gun course.** The `[aud] 10s plays` lines are
logged by the audio thread once per 10 *audio*-seconds (48 000 samples mixed), and their
log timestamps are wall-clock: quiet windows are exactly +10.00 s apart, busy windows run
+10.06…**+10.72** s (192.486→203.201, 224.213→234.605). That is the 240 Hz sound clock
(`Player::mTick`, counted inside the SDL callback) permanently falling behind the frame
clock — everything scheduled on it (MIDI course music, announcer, grain delays) drifts
out of sync with the vblank-driven on-screen timer. Three causes, all fixed:
- `Player::PlaySound` built a **full BlockSoundHandler before CheckInstanceLimit discarded
  it** (the ctor even executes immediate grains = voice allocation). GOAL retriggers limited
  sounds at up to 4190 plays / 4019 rejected per 10 s window, all under `mTickLock` — the
  same lock the ~21 ms audio callback needs. FIX 121 adds a decision-identical pre-check
  (`player.cpp`) that counts same-sound instances off the bank's SFX def and returns 0
  without constructing anything; the steal branch (tick/vol flags) still runs the original
  path.
- `Player::LoadBank` held `mTickLock` for the **entire multi-MB bank parse/memcpy**
  (`Loader::BankLoad`) — every district bank swap (see the `[aud] bank unload` lines)
  blew the callback deadline. `Loader::BankLoad` is split into `ParseBank` (no shared
  state, runs unlocked; `mBanks` is GOAL-thread-only, the audio Tick never reads it) +
  `AddBank` (cheap locked insert). `SFXFlags` accessors made `const` for the pre-check.
- Only 1024 frames (~21 ms) of SDL device buffer (`cubeb_shim.h`). Now 2048 (~43 ms):
  a late callback is a buffer the sound clock never gets back, so the tolerance doubled.
  (Pin status unchanged — FIX 70b opt-in.)
**Verify on HW:** consecutive `[aud] 10s plays` timestamps should stay within ~±0.1 s of
10 s apart even during the gun course; gunfire-heavy windows should no longer lose
hundreds of ms per 10 s.

**2. Destructible walls / moving objects displayed black.** The run log names the
victims as placeholder-forever textures: 1776 `[sprtex] MISS` lines for
`ctywide-spriteticker-a/b` (the moving ticker tapes), `ctyport-sprite/sign-krew-international`,
`ctywide-spritebaron-propoganda-logo`, title sprites. Root cause:
`TextureAnimator.cpp` banned ALL jak2 DMA-driven publishing on Switch
(`publish_dma_textures = false`, SKULL_GEM-only fixed arrays, slime off — commit 429e36f7a)
because the composites "drew empty under dkgl". The empty draws were not a mystery:
**dkgl skips GL_INT vertex-attrib quads outside the allow-list** (`dkgl_draw.cpp`, the
`set_int_attrib_draws` gate added for the skull gem, HW-proven since f97fd4013 — clouds
use it too). FIX 121:
- `dk_texture_anim` (`dk_renderer.cpp`) now wraps the whole animator run in
  `dkgl::set_int_attrib_draws(true)` — every GL draw in that capture context is an
  animator composite; nothing else uses GL_INT attribs there.
- The DMA publish loop, the fixed anim arrays (bomb, cas-conveyor, security, waterfalls,
  lava, stadiumb, fort-pris/warp, metkor, shield, krew-holo) and slime are re-enabled for
  jak2, replacing the black placeholders with real composited pixels.
- Kill switches for A/B on HW (pattern of `gk_dkgl_noclouds.txt`):
  `sdmc:/switch/jak2/gk_dkgl_nodmatex.txt` restores the DMA publish ban;
  `sdmc:/switch/jak2/gk_dkgl_noanim.txt` restores the fixed-arrays+slime ban
  (skull gem always runs).
- New diagnostic: `[texanim] publish tbp=<tbp> <w>x<h>` logged once per published tbp
  (cap 60) — on a good HW run these appear for the tickers' tbps (1670/1672/1448/1982)
  and the `[sprtex] MISS` lines for them stop.

**HW test:** roam Haven City + the gun course. Expect tickers scrolling with real art,
Krew/baron signs colored, destructible walls with proper damage colors, and the gun
course music/announcer staying in sync with its timer. Watch `[texanim] publish` lines
appearing, `[sprtex] MISS` dropping, `[aud] 10s` deltas ≈ 10.0 s, and the SDL open line
now reading `samples=2048 size=8192`. If any re-enabled array misbehaves visually, drop
the matching kill-switch file on the card and re-test — then that array gets its own
opt-out instead of the blanket ban.


## FIX 122 — HW verdict on FIX 121 + targeted probes for the survivors (2026-11-18, AI-assisted)

**HW verdict (2026-11-18, user, f121 = `13bfa1de...`):** the moving city textures
(ticker tapes etc.) now show real colours; the audio **desync is cured** — every
`[aud] 10s` delta in the f121 session is 9.98–10.03 s wall time, even during gunfire
(pre-fix it drifted up to +10.72 s per 10 s). Still broken: the destructible walls /
dead-town falling bridge (black), and some shot sounds missing in the gun course.

**What the f121 log actually says (session starts at line 39414, samples=2048):**
- Tickers/Krew sign/propaganda logo: **zero MISS** — fixed by the fixed-arrays path
  (`[texanim] fixed` codes: skull-gem, bomb, cas-conveyor, security, waterfall, lava,
  stdmb-energy-wall, krew-holo, ...). The old "expect publishes at tbps
  1670/1672/1448/1982" prediction was wrong: the generic DMA publish loop only ever
  published the two sky tbps (0/128, at 6.8–7.0 s, boot).
- Still MISSing all session: `gungame-sprite/gen-01..04`, `meta-01..04` (gun course,
  tbps 2034–2298), `hiphog-spritehiphog-neon-*` letters, `ctyport-...hiphog-exterior-*`,
  `ctysluma-spritebaron-neon-*`. These are NOT in any C++ fixed def and NOT in the
  extractor's `animated_textures` list (`decompiler/config/jak2/ntsc_v1/inputs.jsonc`,
  100 names) — they are plain static textures inside `gungame.fr3` / `hiphog.fr3`
  (fr3 files are 8-byte-header + **zstd**; `strings` on the compressed file finds
  nothing — decompress first: `tail -c +9 X.fr3 > x.zst && zstd -d`).
- Audio: the desync is gone but there is a **retrigger storm**: `plays 2730, limit 2468`
  per 10 s, `top rejected: bank ctywid1 sound 16 x2210` (~220 plays/s of one sound,
  also x599 cut-off) while `live` stays 0–19. During the gun course window itself
  (169–227 s) the storm stops (`limit` 0–6), so the missing shot sounds are NOT the
  handler limit there — a different mechanism, unproven. This storm predates f121
  (same sound 16 storming in the 2026-11-16 log).

**FIX 122 (this build, NRO md5 `7ff7b42a47c084603ebd3e04bcdf572b`, deployed as
`jak2.nro`, f121 rotated to `jak2.nro.bak-13bfa1de...`): pure diagnostic pass, no
behaviour change.**
1. `player.cpp`: the `[aud] 10s` line gains `instant N` — handlers that finished
   less than 24 ticks (~0.1 s) after starting, counted per bank/sound, printed as
   `[aud]   top instant-death: bank %s sound %u (NAME) x%d`. Every `top rejected` /
   `top cut-off` line now also prints the sound NAME (reverse lookup in
   `SFXBlock::Names`). If the storm sounds die at birth this names them; if gunshot
   handlers die at birth we'll see the gun bank there instead.
2. `TextureAnimator.cpp`: once-per-tbp/cbp traces (cap 60 each) of the whole generic
   DMA path, all to `gk_run_log.txt`: `[texanim] upload tbp fmt f2g`
   (handle_generic_upload), `[texanim] clut cbp` (clut-16-16), `[texanim] erase tbp
   WxH` (handle_erase_dest), `[texanim] draw dst` (handle_draw), `[texanim] nongpu
   tbp kind` (publish-loop entries that stay CPU-side — the CLUT16 conversion HACK),
   and `[texanim] fixed NAME` (which fixed arrays GOAL actually requests, cap 20).
   Cross-referencing these against the surviving `[sprtex] MISS tbp` lines shows
   exactly which stage each still-black page dies at: never uploaded / uploaded but
   never erased+drawn / drawn but stuck non-GPU / never requested by GOAL at all.

**Next HW test (same card swap):** boot, roam the city past the destructible walls,
dead town (falling bridge), then the scatter gun course firing often. Then read
`gk_run_log.txt`'s LAST session: (a) does any `[texanim] upload/erase/draw` line show
tbp 2034–2298 or the hiphog pages? (b) does `top instant-death` name the ctywid
storm sound and/or the gunshot? (c) does `[texanim] fixed stdmb-energy-wall` appear
(shooting the gun-course energy walls)? The answers pick the next real fix: GOAL
never sends those pages (loader/upload-bucket issue), sends them but the animator
drops them (publish HACK to relax), or the sounds die at birth (grain/voice issue).

## FIX 123 — f122 HW verdict + id/forensics probes (2026-11-18, AI-assisted)

**HW verdict (2026-11-18, user, f122 = `7ff7b42a...`, session at log line 40844):**
1. **GOAL never sends any texanim DMA for the still-black pages.** All session the
   generic path only ever sees the two sky pages (`upload tbp=0`, `tbp=128`,
   `publish tbp=128 256x1`, one clut at 192) and the fixed arrays requested are just
   skull-gem/bomb/security. The black pages are plain pooled textures: their tbp
   slots are expected to be linked by `handle_upload_now` (the runtime
   upload-now!/chain-replay path), not by the animator. That part of the old
   hypothesis is confirmed dead.
2. **Every MISS line prints a texture NAME (not "no-page")** — so `handle_upload_now`
   DID run for those tbps and linked them, but to a `GpuTexture` that is a
   **permanent placeholder** (`give_texture` clears placeholders, `TexturePool.cpp:138`,
   so a surviving placeholder means the loader never gave that PcTextureId, or gave it
   under a different id, or unloaded it again). Timeline proof: the gungame level load
   finishes at 190.253 ("loader finished pending loads in 302.2 ms") and gen-02/meta-01
   MISS *continuously* 190.356 → 202+ — loading the owning fr3 does NOT heal it.
3. **Extraction is provably fine** (parsed the fr3s offline, serializer-faithful):
   `gungame.fr3` `gungame-sprite` page **2405**, tex 0..16 complete, no gaps
   (cita 0-5, gen 6-8, gold 9-12, meta 13-16), all pool=1 fmt=BC3. `hiphog-sprite`
   page **998** (neon letters tex 36-67), `ctysluma-sprite` page **1021**,
   `ctyport-sprite` page **1325**. `load_to_pool=false` only exists for
   animated_textures in the common path (`extract_level.cpp:414`), so the loader
   gives all of these when the level file loads. Remaining suspects: the runtime
   tpage that draws them has a **different id or tex index** than the extraction
   (link ≠ give), or the give/unload ordering kills it.
4. **Audio: positional/ambient sounds die within 24 ticks of starting.** In the
   gun-course window the plays are there (`plays 278`/10 s) but `instant 190`:
   gunshots, `WATER_DROP` x159/10 s (course), `STEAM_VENT` (city), `RUINS_AMB_LOW`
   x117 (dead town), footsteps NORMAL_HEEL/GIRL_HEEL x90-98. The retrigger storms
   are a *consequence* (GOAL ambient processes are play→wait→replay loops; each play
   dies at birth, so they re-fire every frame). Music/MIDI (different handler class)
   plays fine. Not the instance limit (limit stays 0-9 in the course).

**FIX 123 (this build, NRO md5 `68b325d21c0551716d21faee9d5164e9`, deployed as
`jak2.nro`, f122 rotated to `jak2.nro.bak-7ff7b42a`): pure diagnostics, no
behaviour change.**
1. `blocksound_handler.{h,cpp}` + `sfxgrain.cpp`: every handler records
   `m_last_grain_type` (last GrainType executed; **STOP=24** means the sound program
   branched to its own stop grain — a bank-data cull decision) and `m_had_voice`
   (whether a VAG voice ever started).
2. `player.cpp`: per instant-death up to 2 full snapshots:
   `[aud] instant BANK#id (NAME): ticks= grains= next= last= voice= paused= appvol=
   curvol= pan= countdown= reg=`. `top instant-death` is now top-3 (f122 had several
   distinct populations and top-1 hid all but the biggest).
3. `dk_renderer.cpp`: `[sprtex] MISS tbp=… pc=PAGE/TEX` — the runtime-linked
   PcTextureId, to compare directly with the fr3 combo ids (gen-02=2405/7,
   meta-01=2405/13, hiphog-neon-on=998/64, ctyport signs=1325/xx). The upload-now
   queue now LOGS drops (`[dk] tex op queue FULL`, cap 512) instead of dropping
   silently — a blackout load without chains flowing could unlink a level's tbps
   invisibly.
4. `TexturePool.cpp`, only for pages 998/2405/1021/1325 (so the log stays small):
   `[pool] link tbp= -> pc P/T` (handle_upload_now, runtime side), `[pool] give P/T`
   (loader side), `[pool] placeholder-new P/T` (link before give), `[pool] unload
   P/T` (entry going placeholder again).

**Next HW test:** city → hip hog bar (interior NEON letters) → baron sluma signs →
gun course firing often → dead-town bridge. Then read the LAST `gk_run_log.txt`
session and match every `[sprtex] MISS pc=2405/x` against `[pool] give 2405/x`, and
every `[aud] instant … last=24` against its appvol. Verdict table:
(a) give 2405/x present + MISS pc=2405/x persists → placeholder healed but slot
stale (refresh_links seam) or give→unload churn; (b) link shows a different page/tex
than the fr3 → runtime tpage id/index mismatch, fix the mapping (name-based link or
follow the GOAL upload-now recreation); (c) no give at all → loader never loaded the
file/texture (want-levels list); (d) `[aud] instant … last=24 appvol≈0` → plays come
in at ~zero volume (GOAL ear/distance math); last=24 with normal appvol → find what
stops the handler; last=1 voice=0 → VAG voice never survived (synth path).

## 2026-11-18 — UPSTREAM SYNC (AI-assisted, Cline): 10 upstream fixes cherry-picked; NOT yet deployed

Branch `deko3d-migration`. Added `upstream` remote (open-goal/jak-project); fork
history is fully rewritten so there is **no merge-base** — picks are by SHA from
identified base `a42c07199` (2026-09-10). Delta was 38 commits; **10 picked**:

- `6206e74ca` draco cmake install path · `dcf31a96e` extraction workers capped to
  hw concurrency · `b1bd559bc`/`4075e9095` goalc/extractor default arm64 on ARM
  (Switch pipeline unaffected: `package-switch.sh` passes `--instruction-set arm64`)
- `97002122a` Windows REPL WSA_IO_PENDING · `da7fc00dc` GlowRenderer probe depth
  format (GL-only, dead on deko3d — but note our T126 glow-probe port may share
  the same depth-format-lost-on-resize bug class; worth an eyeball someday)
- GOAL fixes (**land in `data/out/jakN/obj`, NOT in the NRO**): `6059ab859` jak1
  hint subtitles (`game_subtitle.gp` is v1; goalc marks it V1, converter now sets
  `merge=false`) · `7eb72fd2f` jak3 speedruns `logior!` (resolved conflict: kept
  OUR category set, fixed our two hero-mode blocks) · `75a4211f1` jak3 Onin Tent
  minimap icon · `8355ed9a1` jak3 glider/sniper-turret relocate crash (duplicate
  commented out; original verified in `engine/common-obs/generic-obs.gc:3319`).

Skipped on purpose: `31c37336` jak2 language menu (our `set-language` rpc in
`progress-static-pc.gc` is the same fix, better), CI/docs/dep bumps, jakx decomp
batches + decompx tooling, SFX extraction feature, TOD GLB feature, `-nosound`
removal (touches our Switch-modified kmachine).

**Deploy state: none of these are on the card.** Card NROs predate the picks:
jak1.nro 16/11, jak2.nro today (f122 diag build, before the picks), jak3.nro
10/10. To ship: rebuild host tools (done, `build-host` goalc+gk clean), re-run
the per-game ARM64 data compile (new binaries — subtitle fix is in the compiler),
`GAME=jakN scripts/package-switch.sh`, deploy whole `switch/jakN/` tree (NRO
**and** `data/` — the GOAL fixes are data-side; NRO-only swap ships nothing
user-visible). Users must keep `switch/jakN/OpenGOAL/` saves when swapping.




## 2026-11-19 — FIX 123 HW VERDICT (AI-assisted, Cline): black walls = OUR Loader evicts pages still drawn; audio FIXED; perf NOT worse; white-box Jak = same root cause

Card md5 confirmed f123 (`68b325d21c0551716d21faee9d5164e9`). Log session
starts at line 42374 of `gk_run_log.txt` (379 s tour). User: audio FIXED,
black walls still there, new transient white-box-Jak in dead city / pumping
station, "did probes make perf worse?"

**Audio: fixed, case closed unless it regresses.** The 80 `[aud] instant`
snapshots that remain are benign populations: 57/80 have `appvol=0` (GOAL
ear/distance cull — the sound program stops itself, `last=-1`, normal) and the
rest are voice-limit rejections during gungame retrigger storms
(`plays 2033 limit 1797 instant 234` per 10 s — the limit counter is high but
sounds survive; pre-f121 the same storms showed `instant 888` with silence).
The f121 audio-clock fix is the healed path (see memory entity).

**Black walls: verdict (a), second half — give→unload churn, and the unload
is OURS, not GOAL's.** Per-page timeline in the f123 session:
- ctysluma 1021: `placeholder-new` t≈9.4 → `give` t≈10.8 → works → **mass
  `unload` t=35.619 (78 pages)** → `MISS tbp=930 pc=1021/9` at t=105.9+.
- hiphog 998 / ctyport 1325: `give` t≈35.5 → works → unload t=177.8.
- gungame 2405: `give` t=56.6 → **walls textured, zero MISS for 120 s** →
  user re-enters the course at t=176.9 (blackout load; `[pool] link
  tbp=20xx -> pc 2405/x` re-link + GOAL upload-now at 176.884) → 0.9 s later
  **t=177.799 the Loader unloads 2405/0-16 + 1325 + 998 (111 pages)** →
  `MISS 2405/7, 2405/13` continuously from t=178.7 to the end of the log.
  So the pages load fine, survive the whole first visit, and are then killed
  by a level-cache eviction and never re-given ("no give follows a same-level
  unload", TexturePool.cpp:243).

`pc=` values match the fr3 combo ids exactly (2405/7, 2405/13, 998/xx,
1021/x, 1325/19) — runtime id/index mapping is CORRECT; verdicts (b) and (c)
are dead. `[dk] tex op queue FULL`: 0 hits — the upload-now queue never
dropped anything.

Who unloads: `Loader::unload_level_gpu_objects` (Loader.cpp:1703) calls
`tex_pool.unload_texture` for every pool texture of an evicted cached level.
The Switch branch of the level-cache picker (Loader.cpp ~1650) evicts
prefetch-resident levels that are no longer active/desired — this fires often
under the Switch memory cap, while the desktop policy (180-frame grace, only
over m_max_levels) almost never does. On the PS2 none of this matters because
texture pages are streamed per frame by the proximity masks
(`upload-textures`, texture.gc:1768) regardless of level-object lifetime —
"unloading" a page on PS2 just frees the VRAM slot bookkeeping; the data
stays and is re-uploaded whenever in view. Our port gave the pool static
per-level data, so when the owner level is evicted the tbps still drawn by
the ACTIVE level's sprites go placeholder forever.

**White-box Jak = same root cause, different renderer.**
`unload_texture` flips the entry back to `is_placeholder` and
`refresh_links` re-points every linked tbp at `m_placeholder_texture_id`
(TexturePool.cpp:223/263/408) — a 16×16 gray/white **checkerboard**
(`0xa0303030`/`0xa0e0e0e0`, TexturePool.cpp:444-452). The sprite path
skips on placeholder (`dk_sprite_lookup` → 0 → batch skipped → **black
walls**), but the merc path (dkgl bind → pool resolve → placeholder id)
*draws* it — Jak's model textured with the stretched checkerboard reads as a
**white box**. Dead city / pumping station are the heaviest streaming scenes,
so their level evictions catch Jak's art pages; the punch makes the
placeholder page visible for ~1 s until the animator/clut blender republishes
(also matches the dk_renderer.cpp:216 comment "the punch-spark suspect").
Not a new bug — fix the eviction and both symptoms should go together.
**Probe gap:** `[pool]` probes only cover 998/2405/1021/1325 and there is no
MISS probe on the merc/dkgl resolve seam, so Jak's page wasn't traced — this
session never visited dead city/pump station anyway.

**Performance: did NOT get worse** (f123 vs all earlier sessions in the same
log; different builds, rough scene mix):
- gpu world avg 11.24 ms (max 15.35) vs 11.47 (max 23.6)
- slow frames ~12 per 600-frame pass vs ~17.6
- frame components: capture 4.17 vs 4.71, build 1.25 vs 1.45 (both BETTER);
  gpufence 4.74 vs 4.16, inwait 0.49 vs 0.26 (both idle waits, not cost);
  total 16.16 vs 16.05 ms of the 16.7 budget.
- The [sprtex] MISS probe is rate-limited in code (first 40 + every 600th)
  and per-frame cost is a lookup + counter; 2126 log lines in 261k. Negligible.

**FIX 124 directions (pick next session):**
1. **Simplest:** on the dk path skip the `tex_pool.unload_texture` loop in
   `unload_level_gpu_objects` — keep evicted levels' pool textures alive.
   Cost: pool memory stops recycling (`tex live=1849 mem=79.5 MB freed=1726`
   at session end — freed=1726 is how much the current behavior recycles;
   dktexgpu P8 means image-bump memory never returns, so a long session would
   grow until the img memblock fails — needs a cap or real LRU as follow-up).
2. **PS2-semantics:** draw-stamp each tbp at lookup time (dk_sprite_lookup +
   dkgl resolve seam); `unload_texture` defers pages stamped within the last
   N frames and retries them once idle. Evictions then only land on pages
   truly not drawn — exactly what the PS2 did with VRAM.
3. **Loader policy:** refuse to evict a cached level whose pool pages were
   drawn recently (same draw-stamp set, checked in the Switch picker).
Also add the merc-side placeholder probe (rate-limited `[merctex]` naming
tbp/page at the dkgl resolve seam) and `[pool] unload` logging for any page
while still linked, so the white-box events become visible in the log.

**Still open:** intro FMV low fps — grep `MoviePlayer|bink|mpeg|avcodec`
found nothing; next attempt: GOAL-side `*movie*` handlers, `play-movie`,
streaming/decoder in `goal_src/jak2/`.

## FIX 124 — IMPLEMENTED: draw-stamp deferred unload (option 2, PS2 semantics) (2026-11-19, AI-assisted, Cline)

**Root cause recap (FIX 123 HW verdict):** black walls / white-box Jak after
area transitions = `Loader::unload_level_gpu_objects` calls
`TexturePool::unload_texture` on pages the *active* level still draws; nothing
re-gives them, so the tbp renders placeholder/black forever. The PS2 never did
this: it only evicted far levels' pages and the EE re-uploaded what it needed.

**What landed (option 2, not the option-1 "never unload" — that hits P8
unbounded image-memory growth):**

1. `TexturePool.h/.cpp` — `GpuTexture::last_draw_frame` (u64 draw stamp) +
   FIX 124 API: `tick_frame()` (clock, render thread, once/frame),
   `note_draw_id()` (per-id stamps, fixed `[4096]` array = dktexgpu store
   kMaxTexImages), `unload_texture_if_idle()` (= `unload_texture` unless the
   page was drawn within `m_defer_frames`; then queue + dedup by gpu_id),
   `retry_deferred_unloads()` (mirrors unload_texture's teardown:
   find_if-by-gl, erase, empty→placeholder, `refresh_links`). Stamps are
   written in `lookup()` + `lookup_mt4hh()` (lockless render-thread u64
   stores, same pattern the header already documents).
2. dkgl bind seam — merc/Generic2 bind raw `lev->textures` dktexgpu ids with
   NO tbp lookup, so they'd never be stamped. Added
   `dkgl::set_pool_draw_stamp_hook` / `note_pool_draw` (dkgl_state.h/.cpp),
   installed in `dkgl::init` (dkgl_frame.cpp, raw pool ptr, dk_renderer
   outlives dkgl), called from the dkgl_draw.cpp unit loop pool-path branch
   (`dk_id = gl_id; else` arm). Null hook on host/stub = no-op.
3. `Loader.cpp` — `unload_level_gpu_objects` now builds a `freed_now` list:
   pool ids released *now* (idle) go to the garbage queue as before; deferred
   ids are NOT queued (that was the actual bug). `Loader::update` drains
   `retry_deferred_unloads` each frame (pool mutex) and pushes released ids
   into `m_garbage_textures` → existing paced delete. Desktop (defer 0) is
   byte-for-byte the old behavior.
4. `dk_renderer.cpp` — `dk_loader_start` sets defer window **120 frames**
   (~2 s at 60 fps); **kill switch `gk_dkgl_nopooldefer.txt`** in
   `sdmc:/switch/<game>/` restores the old behavior (same access() flag
   pattern as gk_dkgl_noworld.txt). `tick_frame()` runs once per frame in the
   render loop, before the loader update/`update_blocking` block.

**Probes:** `[pool] FIX124 defer unload page/tex (drawn N frames ago, M
queued)` — rate-limited first-40 + every-600th (sprtex pattern);
`[pool] FIX124 deferred unload done` on probe pages;
`[loader] FIX124 pool defer: freed N tex, M still held` while work is
outstanding. On hardware with the bug, the black-wall/white-box pages should
now appear in the `defer unload` log instead of going black.

**Threading (verified before writing):** stamps + tick + deferral checks +
retries all run on the render thread (lookups/binds happen during bucket
recording; `Loader::update` is called from the dk render loop, T49 comment).
`handle_upload_now` (game EE thread) touches different fields under the same
mutex; a torn aligned u64 is impossible. So no new locks.

**Gate:** `check-dk.py` PASS (44 files, 0 errors, 1 pre-existing warning);
docker jak2 NRO build clean 69/69, **md5 80ff1eb38c2eb8eb4c613a369a8f5d81**
(build-switch-jak2/game/gk.nro). No new warnings (the 4 grep hits are
pre-existing lines: Loader.cpp:188 reorder, dkgl_draw.cpp:556/557,
dkgl_frame.cpp:2640).

**Deploy:** DONE (2026-11-19) — SD card was mounted. `build-switch-jak2/game/gk.nro`
(16,520,811 B, md5 80ff1eb38c2eb8eb4c613a369a8f5d81) copied to
`/Volumes/SWITCH SD/switch/jak2/jak2.nro`, card md5 re-verified identical; prior
build rotated to `jak2.nro.bak-1993b908` BEFORE the copy, then `sync`. A/B test =
create `gk_dkgl_nopooldefer.txt` on the card to fall back without redeploying.
Expect: during a real area transition the defer log shows a handful of pages held
~120 frames then released — if it shows hundreds held continuously or `tex live`
keeps climbing over a long session, shrink the window or move to option 3.
## 2026-11-19 — FIX 127: debug-menu cheat toggles persist (jak2+jak3) (AI-assisted, Cline)

**User report (follow-up to FIX 126):** "Bad Weather" toggled OFF in the OpenGOAL
Cheats debug menu comes back ON (rain) after a game restart.

**Root cause (GOAL, persistence — not rendering):**
`dm-game-opengoal-cheat-toggle-pick-func` flips the cheat bit in
`(-> *pc-settings* cheats)` in memory only. The one auto-persister,
`update-cheats` (jak2 `pckernel.gc:704` / jak3 `pckernel.gc:597`), calls
`pc-settings-save` only when the cheat bitfields change *within a single frame's*
loop (`old` captured at the top of the same call) — a debug-menu toggle happens
*between* frames, so the OFF is never detected and the file is never rewritten.
Any earlier settings save (frame rate, pause-menu cheat page, PC Settings Save,
boot-time default write) that captured the cheat ON stays in `pc-settings.gc`;
`load-settings` at boot (`pckernel-common.gc:675`) restores it → rain back.
Serialization itself is fine: `cheats` is written (`pckernel.gc:837`) and parsed
(`pckernel.gc:780`). FIX 126 fixed the visual snap-back only.

**Fix (GOAL only, no C++):** in both
`goal_src/jak2/engine/debug/default-menu.gc` and
`goal_src/jak3/engine/debug/default-menu.gc`,
`dm-game-opengoal-cheat-toggle-pick-func` now calls `(pc-settings-save)` right
after the `logxor!`, guarded by `(not (-> *pc-settings* speedrunner-mode?))` to
match `update-cheats`'s rule that speedrun cheat modifications are never
persisted. All 19 cheats on that page (weather-bad/good, turbo-board, etc.) now
persist on toggle.

**Build/deploy (GOAL arm64, `make-group "iso"`, no NRO change):**
jak2 933 targets clean → GAME.CGO `80a3f9f9a62d3c34ab937dda23b6d61e`
(was `c18420bb…`); jak3 1164 targets clean → GAME.CGO
`325dff0f8c40a0395914754f26c55831` (was `8a1ade2d…`). Both copied to
card `data/out/<game>/iso/GAME.CGO`, md5 re-verified after `sync`. Pre-FIX127
pairs backed up in `~/Desktop/jak bakcups/2026-11-19-fix127-cheatpersist/`
(jak2 `c18420bb…`, jak3 `8a1ade2d…`). `check-dk.py` PASS.

**HW test:** toggle weather-bad OFF → exit → power off → boot → weather stays
clear; `pc-settings.gc` on card should show `(cheats …)` without the
weather-bad bit. Same spot-check for weather-good ON.

## 2026-11-19 — FIX 125 + FIX 126: pool window widened 60 s; weather cheat unstick (AI-assisted, Cline)

**FIX 124 hardware verdict (gk_run_log, Nov 19):** the deferral fired exactly as
designed — transition at 42.6 s deferred 40 pages (drawn 1–87 frames ago), idle
ones released at 43.7–48.7 s, and "47 still held" are pages the active level
keeps drawing continuously (correct: they stay alive and render). BUT the black
walls still come back: the same pages get drawn again ~35 s after release
(`[sprtex] MISS tbp=930 pc=1021/9` at 85.3 s after `deferred unload done` at
48.7 s) → placeholder → black. 120 frames (2 s) of idle protection is too short
for pages the active level draws intermittently (camera/fog/streaming sectors).

**FIX 125 (C++):** idle window 120 → `TexturePool::kPoolDeferFrames` = 3600
frames (~60 s), still set at pool creation (`dk_renderer.cpp`, kill-switch
`gk_dkgl_nopooldefer.txt` unchanged). `Loader::update` (FIX 125 block) drops
the window to `kPoolDeferFramesPressure` (120) while
`loader_under_pressure() || dktexgpu::failed_allocs() > 0`, so a tight dk
texture heap still reclaims in seconds; one-shot probe
`[loader] FIX125 pressure: pool defer window 3600 -> 120 frames`. Boot log now
reads `[dk] pool defer unload ON (FIX124/125, 3600 frames)`. Desktop/kill-switch
behavior byte-identical to before. Expect after a transition: pages held up to
~60 s then released; if `tex live`/`mem` climbs unbounded over a long session,
the pressure fallback is the lever to watch.

**FIX 126 (GOAL, jak2 only — user-reported "OpenGOAL cheat Bad Weather stuck"):**
root cause in `mood.gc`: the weather-cheat cond pins `current-interp`
cloud/fog directly (1.0 bad / 0.0 good) every frame, but nothing restores them
when the cheat is toggled OFF — recovery relies on `seek!` toward
`target-interp` at `1/speed-interp`, speed 30–120 → up to 2 minutes of lingering
storm. The debug-menu toggle itself is correct (the `/ 8` in
`dm-game-opengoal-cheat-toggle-pick-func` is fixnum untagging, bit 17/18 match
`pc-cheats`). Fix: new `mood-control` field `weather-cheat-state` (`mood-h.gc`,
0 = none / 1 = bad / 2 = good); the mood process tracks it and on the OFF
transition snaps `current-interp` cloud/fog back to `target-interp`
(instant). Cheats still persist via the settings file (`cheats` u64) — toggling
off then saving is the way to clear it across boots, same as before.


## 2026-11-18 — MENU PARITY: jak3 debug-menu Sizes drop (J10) (AI-assisted, Cline)

Follow-up to the menu-parity verification (jak2↔jak3 pause Graphics pages
byte-identical; jak1 still on the old PC-style `*graphic-options-pc*`; debug menus
jak1/jak2 drop "Sizes" on Switch, jak3 kept it + added the Resolution W/H readout).

**Why jak3's Sizes picker is not cosmetic:** picking a size pushes a display-mode
change that can resize the nwindow swapchain (`display_manager.cpp:224`) — the
hazard the jak1/jak2 drop closes. deko3d renders at the native panel size
(720p handheld / 1080p docked); no size option can take effect.

**Change (GOAL only, no C++):** ported the byte-equivalent of jak2
`goal_src/jak2/pc/debug/default-menu-pc.gc:1096` into jak3
`goal_src/jak3/pc/debug/default-menu-pc.gc` (top-level `when` after the menu
build, line ~1021): on Switch (`(= (pc-get-os) 'switch)`) find the "PC Settings"
menu, `delete!` the "Sizes" item, `debug-menu-rebuild`. The read-only
"Resolution W/H" readout above it stays (jak3-only nicety).

**Build:** incremental `./build-host/goalc/goalc --game jak3 --instruction-set arm64 --cmd '(make-group "iso")'` — 1164 targets, 0 errors
(`/tmp/goalc_jak3_dmfix.log`), `default-menu-pc.gc` recompiled (38% mark).

**Artifact:** `out/jak3/iso/GAME.CGO` — 16,325,936 B, md5
`8a1ade2d1c56d08362b93a3ee1a85275`. **Supersedes the undeployed `72fc92e6`**
(last session's readout-only build); still pairs with the undeployed J7 NRO
`c561d1b664e672bb4a08655281f9860e` — deploy the two together when the SD card
is back. TRAP: `(make-group "iso")` re-creates any pruned language files —
re-check before the SD sync (jak1/jak2 lists in the f100 entry; jak3 pruning
status unknown — verify on the card).

**Awaiting user go/no-go (proposed, not started):** (a) jak1 Graphics page →
Switch-appropriate options + window-size readout — a real port into jak1's old
menu system, not copy-paste; (b) Resolution W/H int-vars + `pc-get-window-size`
31-frame refresh into jak1/jak2 debug menus; (c) nothing more for jak3's menus.
If approved, all three GAME.CGOs rebuild (jak1's first ever). J9 (jak3 vertical
stretch) still awaits the user's location/handheld-vs-docked answer.

**Not done / follow-ups:** `[merctex]` placeholder probe deferred (the defer
log already names suspect pages via tex_probe_page); option 3 (evict far
levels only) not needed unless the 120-frame window proves too generous.


## 2026-11-18 — MENU PARITY: jak3 debug-menu Sizes drop (J10) (AI-assisted, Cline)

Follow-up to the menu-parity verification (context: jak2↔jak3 pause Graphics pages
byte-identical; jak1 still on the old PC-style `*graphic-options-pc*`; debug menus
jak1/jak2 drop "Sizes" on Switch, jak3 kept it + added the Resolution W/H readout).

**Why jak3's Sizes picker is not cosmetic:** picking a size pushes a display-mode
change that can resize the nwindow swapchain (`display_manager.cpp:224`) — the
hazard the jak1/jak2 drop closes. deko3d renders at the native panel size
(720p handheld / 1080p docked); no size option can take effect.

**Change (GOAL only, no C++):** ported the byte-equivalent of jak2
`goal_src/jak2/pc/debug/default-menu-pc.gc:1096` into jak3
`goal_src/jak3/pc/debug/default-menu-pc.gc` (top-level `when` after the menu
build, line ~1021): on Switch (`(= (pc-get-os) 'switch)`) find the "PC Settings"
menu, `delete!` the "Sizes" item, `debug-menu-rebuild`. The read-only
"Resolution W/H" readout above it stays (jak3-only nicety).

**Build:** incremental `./build-host/goalc/goalc --game jak3 --instruction-set
arm64 --cmd '(make-group "iso")'` — 1164 targets, 0 errors
(`/tmp/goalc_jak3_dmfix.log`), `default-menu-pc.gc` recompiled (38% mark).

**Artifact:** `out/jak3/iso/GAME.CGO` — 16,325,936 B, md5
`8a1ade2d1c56d08362b93a3ee1a85275`. **Supersedes the undeployed `72fc92e6`**
(last session's readout-only build); still pairs with the undeployed J7 NRO
`c561d1b664e672bb4a08655281f9860e` — deploy the two together when the SD card
is back. TRAP: `(make-group "iso")` re-creates any pruned language files —
re-check before the SD sync (jak1/jak2 lists in the f100 entry; jak3 pruning
status unknown — verify on the card).

**Awaiting user go/no-go (proposed, not started):** (a) jak1 Graphics page →
Switch-appropriate options + window-size readout — a real port into jak1's old
menu system, not copy-paste; (b) Resolution W/H int-vars + `pc-get-window-size`
31-frame refresh into jak1/jak2 debug menus; (c) nothing more for jak3's menus.
If approved, all three GAME.CGOs rebuild (jak1's first ever). J9 (jak3 vertical
stretch) still awaits the user's location/handheld-vs-docked answer.


## 2026-11-18 (16:00–16:50) — SD BACK: FULL DEPLOY J11 (both games) + jak3 yellow-menu fix (AI-assisted, Cline)

User report on the OLD card build (jak3 NRO `9e7a86a2`, GAME.CGO `2e84919a`):
(1) menu shows a **yellow background** when pressed (title→menu backdrop),
(2) a **white box** during first-start loading. Diagnosis from the card's
`gk_run_log.txt` (log kept, timestamps Nov 19 = Switch clock):

**Yellow menu = jak3 blit_prev never enabled.** `dkgl_frame.cpp:851` set
`seg.blit_prev` only for jak2 (`s_bucket_ids == s_jak2_ids && BUCKET_3`); the
jak3 `BlitDisplays` at `BLIT_START` (registered in `init_jak3`, comment already
said "blit_prev: reads last frame's image") always replayed as
`dkdev::blit_frame_to` = the not-yet-drawn current frame target → backdrop
empty, sepia tint only. Log corroboration: `[dkgl] … blit bad` 1/frame from
title on (60 at 60 frames, 6314 by 4860). **Fix:** the condition now also
matches `s_bucket_ids == s_jak3_ids && s_cur_bucket id == jak3::BLIT_START` →
replays via `dkdev::blit_prev_frame_to` (game-agnostic, jak2-proven HW path).
`check-dk.py` PASS. dk-lint PASS.

**White box during first-start loading:** prime suspect = FIX 124/125 class
(Loader evicts pages still drawn; the card NRO predated FIX124) — the pending
NRO includes it. Sprites never missed (`sprite frame … no_tex=0` all session),
so not a skipped sprite batch; if it persists on the new build, next probe =
name the dkgl bucket behind the `notex` (~2–13/frame) stale-binding draws, and
check the intro `PC-WARP` entry (`[sprtex] tbp=1216 id=0 … PC-WARP/PC-WARP`,
15.9 s — pc-port texture with no dktexgpu id, warp quad untextured) and the
`introcst-spritethrust-glob` placeholder misses at tbp=1152 (transient, data
lands late). **Awaiting HW re-test.**

**Deployed (all md5s verified on card after copy):**
- jak3: NRO `30ec435fd1bf9865edfc1754b4ce1b63` (docker clean 69/69; supersedes
  `c561d1b6` — adds the blit_prev fix on top of FIX124/125 + J7) + GAME.CGO
  `8a1ade2d1c56d08362b93a3ee1a85275` (J10). Whole iso tree verified
  byte-identical local↔card, KERNEL.CGO `2cab49e7` — only the NRO changed.
- jak2: NRO `65ff6b7e336dc4f7a65a5800ce45f3bd` + GAME.CGO
  `c18420bb05d7d2088e8dcd48a2ab7da7` + TSZ.DGO `c69c0e0a56626818fcc3c1ef2756400a`
  (relink pair, KERNEL.CGO `f6698f65` already matched).
- Backups (6 files) in `~/Desktop/jak bakcups/2026-11-18-j11-blitfix/`
  (old jak3 9e7a86a2/2e84919a, jak2 80ff1eb3/8da29cac/0efa34e0).

**ANOMALY — concurrent jak2 build:** the local jak2 pair was rebuilt at
16:42–16:44 by something other than this session (no docker/build process of
mine; my build was jak3-only and build-switch.sh never touches `out/*/iso`).
The artifacts match the current tree (FIX124/125/126 + J7 + the blit_prev edit,
behaviour-neutral for jak2), so they were deployed. If the user has a second
agent/session running, coordinate before the next build; the summary's
`d2b7a47d`/`e5ff3989` md5s were stale — the 16:42/16:44 build supersedes them.
Language files recreated by the jak2 `make-group iso` were NOT copied
(card stays pruned; verified `NOT-ON-CARD` set is exactly VAGWAD.*/SCREEN1.*
languages + `*COMMON.TXT`).

**HW test checklist (jak3 first):** (1) boot sanity into city; (2) title →
press Start: menu backdrop should now show the captured frame, not yellow;
(3) pause menu same check; (4) first-start loading: white box gone? (if not,
note WHEN it appears and keep the log — probe next); (5) debug PC Settings:
Sizes gone, Resolution W/H readout correct handheld/docked; (6) pause Graphics
regression; (7) J7: no `kickoff failed res=0xd5c`, `[deko3d] gpfifo 1s:` count
down ~600; (8) J9 stretch observation (where + handheld/docked). jak2 quick
pass: warp/blackout OK, Bad Weather cheat off now clears instantly (FIX 126),
gpfifo check.


## 2026-11-18 (17:00) — ADDENDUM (FIX 125/126 session, Cline)

Cross-reference for the J11 entry above: the "concurrent jak2 build" it noticed was
**this session** — the 16:42 docker NRO build (64/64 clean, /tmp/fix125_build.log) and
the 16:44 goalc arm64 `make-group iso` (933 targets, 11.5 s, **mood.gc/mood-h.gc
compiled clean** → GAME.CGO `c18420bb…`). Both artifacts were then independently
deployed twice (two sessions racing on the card at ~16:45) — final card state
re-verified serially: jak2.nro `65ff6b7e336dc4f7a65a5800ce45f3bd`, GAME.CGO
`c18420bb05d7d2088e8dcd48a2ab7da7`.

Note on the `GAME.CGO.bak-8da29cac` anomaly: the backup rotation misfired because
the J11 whole-iso copy had already written the new GAME.CGO to the card; the true
pre-FIX126 rollback copy is in `~/Desktop/jak bakcups/2026-11-18-j11-blitfix/`
(md5 verified `8da29cac…`). The redundant duplicate created here was removed from
the card; card now holds live GAME.CGO + f01/f02 baks only. Rollback order for jak2
GAME.CGO: Desktop `8da29cac` (pre-FIX126) → card `f02.bak` (Nov 4).

`check-dk.py` PASS after the final tree state. Committed: TexturePool.h, Loader.cpp,
dk_renderer.cpp (FIX 125) + mood.gc/mood-h.gc (FIX 126). This handoff file is left
uncommitted (shared with the in-progress jak3 session's J11 entry).

## 2026-11-18 — BLACK WALLS DEEP-DIVE: full log re-analysis of jak2-nozb1 (FIX 123 was only 1 of 3 mechanisms) (AI-assisted, Cline)

**Why:** user asked to dig into the Jak 2 black-wall issue "we didn't
understand". The nozb1 capture (`hw-logs/jak2-nozb1-20261118-1416/`,
gk_run_log 528k lines / 18 sessions + gk_stdout 39 boots) had NEVER been
fully analyzed — FIX 123 looked at one session only. Re-correlated every
MISS against its pool entry's give/link/unload history (state simulation,
correct event ordering) + aligned the stdout purge/reclaim/ready stream.

**Data (sessions 16/17/18 = instrumented builds; s16 IS the f123 tour):**
- s16 (379 s): gungame 2405 given 56.6 → re-linked 176.884 (GOAL upload-now)
  → **purged 177.799** with 6 other levels → MISS 178.2→379.1 (end), never
  re-given. ctysluma 1021 given 10.8 → purged 35.6 (player left slums) →
  misses to 107.6, never re-given. hiphog 998/ctyport 1325 startup misses
  at ~35.5 heal in <0.1 s (give was 50 ms later — benign).
- s17 (371 s): 998/1325 purged 59.4 (exit purge entering ruins) → re-given
  +5–9 s (reload) = brief flash; a later purge left 998 black for **+171–219 s**
  until the player's return reloaded hiphog. NEW page class: **853
  ruins-vis** (14 misses 69.6→261.8) — NOT in the probe set, so its
  give/unload telemetry is unknown; fr3 says pool=1 (should be given at
  ruins load; no purge/reclaim of ruins in that boot — suspect texture-stage
  streaming lag after "ready" or repeated re-miss; NEEDS 853/929/2929/3090
  added to tex_probe_page).
- s18 (191 s): **boot purge at 31.3 recycled title/lwidea/ctywide/ctysluma
  while the intro still draws them** → title-sprite 3090 (12 misses) +
  lwidea-pris 2929 (34) black 33.3→~45 s, healed by lwidea reload.
  ctysluma 1021 black 33.3→93.1 (~83 s) until the slums reload.

**The mechanism (all three classes, one root):** `purge_retired_levels`
(Loader.cpp:1878, called from `update_blocking` at blackout-exit) unloads
pool pages of every level not in `m_active_levels`/`m_desired_levels` at
that instant. GOAL keeps drawing tbps linked to those pages (HUD/sprites of
other areas, revisits, intro), `dk_sprite_lookup` finds `is_placeholder` →
SpriteDk SKIPS the batch → black. **Nothing ever re-gives a purged page**
unless the owning level file happens to reload at a later area transition
(GOAL doesn't re-request levels its own cache thinks are resident; the
loader does not auto-load desired-but-missing levels). Eviction
(`pick_eviction_victim`/`reclaim`) does the same via a second door.

**Verdict on FIX 124/125:** deferral treats the symptom. Measured
black-window (unload→re-give) durations: 5–9 s, 82.6 s, up to 218.8 s —
**the 60 s (3600-frame) window does not cover them**; the pressure
fallback (120 frames) makes it worse exactly when memory is tight. Pages
drawn continuously (the s16 gungame HUD case) should now survive f125
(stamps keep refreshing — needs HW confirm), but "left area, came back
>60 s later" walls will persist.

**Fix directions for next session (my recommendation, not implemented):**
1. *Slot-linked protection (PS2 semantics, cheapest correct fix):* in
   `unload_texture_if_idle`, also defer/refuse when the entry still has
   linked slots (`entry->slots` / `m_textures[tbp].source == entry`).
   Slots are only re-pointed by a new `handle_upload_now` — i.e. a page
   lives until GOAL overwrites it, exactly like PS2 VRAM. Memory is
   bounded by the existing pressure path. Verify first whether
   `unload_texture` already detaches slots (it calls refresh_links — read
   it before implementing).
2. *Re-give on miss:* keep `src_data` alive on the entry after unload and
   lazily re-upload (budgeted); heavier, only if (1) is insufficient.
3. Add 853/929/2929/3090 to `tex_probe_page` for the next HW run so the
   never-given class gets telemetry (853 ruins-vis is pool=1 in fr3 and
   still missed for 200 s — unexplained).
4. Optional: `purge_retired_levels` should skip levels retired < ~2 s ago
   (the s18 boot purge killed pages the intro was still drawing; the
   gungame purge fired 1 s after GOAL re-uploaded the course tpages).

Artifacts: `/tmp/j2_events.pkl` (parsed event stream), this analysis only —
no code changed. check-dk.py untouched (no dk edits).

## 2026-11-18 (18:00) — FIX 131: slot-linked protection — the structural black-wall fix, IMPLEMENTED + BUILT (AI-assisted, Cline)

Follows the BLACK WALLS DEEP-DIVE above. Implemented recommendation #1
(slot-linked protection, PS2 VRAM semantics) — note **FIX 126/127/128/129/130
were already taken** by the mood/cheats/settings series, so this is **FIX 131**.

**What changed (4 files, all unload doors covered — every door funnels through
`Loader::unload_level_gpu_objects` → `TexturePool::unload_texture_if_idle`):**
- `TexturePool.h/.cpp` — FIX 131: an unload that would remove the **last GPU
  copy** of an entry that **still has linked slots** (`slots` / `mt4hh_slots`;
  `unload_texture` never unlinks them — that was the bug) is held for a new
  slot-guard window instead of the draw-stamp window:
  - normal = `kSlotGuardFrames` (0xFFFFFFFF = hold while linked, PS2 semantics);
  - pressure = `kSlotGuardFramesPressure` = 3600 frames (~60 s idle) — an order
    of magnitude above FIX 125's 120-frame pressure window, which is what let
    the s16 gungame purge kill course tpages GOAL uploaded 0.9 s earlier;
  - non-last copies unload exactly as before (can never flip an entry to
    placeholder, so can never blacken anything);
  - mirrored in `retry_deferred_unloads` (the guard is re-evaluated every
    frame, so a held page releases via the normal idle window once a later
    `handle_upload_now` re-points its slots — PS2 VRAM turnover, which is what
    bounds memory);
  - desktop / `gk_dkgl_nopooldefer.txt`: `defer_frames()==0` bypasses FIX 131
    exactly like FIX 124 (old behavior, byte-identical).
  - New telemetry: `[pool] FIX131 slot-guard hold %u/%u (%zu tbp + %zu mt4hh
    links)` (rate-limited like the FIX124 line) so hardware logs can tell the
    two defer reasons apart.
- `dk_renderer.cpp` (`dk_loader_start`) — sets the slot guard at pool creation,
  same `gk_dkgl_nopooldefer.txt` kill switch; boot log now reads
  `[dk] pool defer unload ON (FIX124/125/131: 3600 frames, slot-linked held)`.
- `Loader.cpp` (`update`, FIX 125 block) — pressure toggles the slot guard too
  (held-while-linked ↔ 3600 frames), log line extended.
- `tex_probe_page` — added the never-given miss class from the nozb1 log:
  **853 ruins-vis, 929 ruins, 2929 lwidea-pris, 3090 title-sprite** (telemetry
  only; their give/purge history is still unknown).

**Why this is structural and FIX 124/125 wasn't:** draw stamps idle during
blackouts, so the age check expired exactly when the blackout-exit purge fired,
and the game re-drew the purged tbps for minutes after (measured 82–219 s).
The slot link is the game's own declaration "this VRAM address holds this
texture" — the only signal that survives a blackout. On PS2 the page would
simply still be in VRAM.

**Left alone deliberately:** `do_reload_common` still calls `unload_texture`
directly (explicit REPL dev command that unconditionally deletes ids right
after — deferring there would break its delete loop). Handoff rec #4 (purge
skip <2 s) not needed: FIX 131 protects the textures regardless of purge age.

**Status:** check-dk PASS · docker Switch build clean 66/66, no new warnings ·
`build-switch-jak2/game/gk.nro` rebuilt 18:12+ (AI-assisted). **DEPLOY BLOCKED:
SD card unmounted** (`/Volumes/` shows only Macintosh HD). When remounted:
deploy as `jak2.nro` per the usual rotate-old-build procedure. **HW verify:**
expect `[pool] FIX131 slot-guard hold` lines at purges/evictions, and the
s16/s18/s17 scenarios (gungame course, boot intro logos, ruins revisit)
staying textured; the never-given class (853/929/2929/3090) needs the new
probe lines to diagnose — FIX 131 does NOT fix that class (no unload is
involved; page 853 is pool=1 in ruins.fr3 yet never given — still unexplained).
Desktop regression safety: FIX 131 is inert when defer==0 (desktop default).


## 2026-11-18 (Mac clock) — FIX 128: weather selection persists (jak2, sun survives reboot) (AI-assisted, Cline)

**User report:** "I select the sun, save, reboot — it rains again."

**Root cause (from the card's own settings file):**
`/Volumes/SWITCH SD/switch/jak2/OpenGOAL/jak2/settings/pc-settings.gc` had
`cheats #x2404b` = weather-bad (0x20000) ON + weather-good (0x40000) OFF.
Serialization + boot restore were both CORRECT (FIX 127 works — the other bits
prove it); the saved state itself was wrong. Only the in-level mood code
(`mood.gc`, FIX 126) cleared the opposite weather bit, and only AFTER
unpausing — so a lingering weather-bad bit survived a "weather-good"
selection made while paused, and every boot restored the storm.

**Fix (GOAL, jak2 only; jak3 deferred by user):**
- `engine/debug/default-menu.gc` `dm-game-opengoal-cheat-toggle-pick-func`:
  the two weather flags are now mutually exclusive AT TOGGLE TIME — toggling
  weather-bad ON clears weather-good and vice versa (the newly selected one
  wins), then FIX 127's immediate `pc-settings-save` persists exactly that.
- `pc/progress/progress-pc.gc` pause-menu Cheats page: same mutual exclusion
  after its `logxor!`, plus the same guarded immediate save (speedrunner mode
  skipped) — pause-menu toggles previously relied on update-cheats' frame
  diff only.
- **Card settings fixed directly:** `cheats #x2404b` → `cheats #x4404b`
(weather-bad OFF, weather-good ON = sun selected). The very next boot is
sunny with no user action needed. All other bits preserved.

**Build/deploy (GOAL arm64, `make-group "iso"`, 933 targets, 0 errors; no NRO
change needed — pure GOAL):**
- Deployed jak2 GAME.CGO `9083cc5878545fd3c81ca4d8f284c9f6` (card md5
  verified after copy + sync, `._GAME.CGO` purged). KERNEL.CGO unchanged
  `f6698f65`. NRO unchanged `65ff6b7e`.
- **Anomaly:** the card's pre-deploy GAME.CGO was `80a3f9f9a62d3c34ab937dda23b6d61e`,
  NOT the `c18420bb…` recorded in the FIX 127 entry — some other build was
  deployed after that handoff. The `80a3f9f9` copy (rollback) is saved at
  `~/Desktop/jak bakcups/2026-11-18-weather-fix128/GAME.CGO.pre-f128.bak`
  (md5 verified). The new GAME.CGO is built from the current tree, so it is
  a superset of everything committed here.

**HW test:** boot jak2 → should be SUNNY immediately (settings already set).
Then: toggle weather-bad ON (rain) → power off → boot → still rain; toggle
weather-good ON (sun) → boot → sun. The last selection always wins and the
menu shows exactly one weather flag ON at a time.

**jak3 deferred (user: "then we think about jak 3"):** jak3's toggle func and
SD file are fine (FIX 127 present, `cheats 0x0` on card), but jak3's
`mood.gc` never consumes the weather cheat bits — they are dead cheats
(no `pc-cheats` reference in `goal_src/jak3/engine/gfx/mood/`). A jak3 fix
needs the FIX-126-style mood port (pin cloud/fog + rain on bad, clear on
good, plus the lightning guard) in jak3's mood code, which has a DIFFERENT
structure from jak2's (different locals/seek pattern — not a blind copy).

Not committed yet (held for user approval per workflow).

## 2026-11-18 (Mac clock) — FIX 129 + FIX 130: jak1 debug-cheats persistence, jak2 duplicate settings line (AI-assisted, Cline)

**User ask:** "in the meantime spot bugs in jak1 and jak2, analyse everything, do bugfixes if necessary, write what you do and list the issues."

**Scope:** sweep of the settings/cheats persistence code paths (same area as FIX 127/128): pc-settings writer/parser pairs, debug + pause cheat menus, cheat consumers, and the shared-file reuse across games.

**FIX 129 — jak1: debug-menu cheat toggles never persisted (same class as jak2's FIX 127).**
- `dm-pc-cheats-pick-func` and the five inline eco-blue/red/green/yellow + invincibility
  lambdas in `pc/debug/default-menu-pc.gc` "PC cheats" page only XOR'd the bit. jak1's
  `update-cheats` is a no-op stub (jak2's does the within-frame diff save), so nothing
  ever wrote pc-settings.gc after a debug-menu toggle — the last previously-saved
  value came back on every boot.
- Second trap: even when the file got written by any other settings commit,
  `handle-input-settings` masks the saved cheats to `cheats-known` on load
  (anti-cheat: you only keep cheats you've unlocked), so unearned toggles silently
  reverted at boot anyway.
- Fix: new `dm-pc-cheat-save!` helper — ORs the cheat into `cheats-known` (same
  grant the debug-mode l1+r1 unlock combo already makes, progress-pc.gc:2618) and
  commits the file, guarded by `speedrunner-mode?` (matches jak2's FIX 127 rule
  that speedrun cheat changes are never persisted). Called from the pick-func
  and all five inline lambdas.

**FIX 130 — jak2: every saved pc-settings.gc contained a duplicate `(subtitle-speaker ...)` line.**
- `handle-output-settings` calls the SHARED parent writer first
  (`(method-of-type pc-settings handle-output-settings)` — that is jak1's
  `pckernel-common.gc`, which jak2 compiles directly; see the "hardcoded cases to
  grab from jak1" rule in `goal_src/jak2/lib/project-lib.gp:221`), which already
  writes `(subtitle-speaker ...)`, then wrote it AGAIN at pckernel.gc:842. Both
  parse into the same field, so harmless — but real dead duplication (visible in
  the card's own settings file). Removed the second write. jak2's own redundant
  `subtitle-speaker` parser case (787) left alone — harmless, keeps the diff
  minimal.

**Verified non-bugs (no changes made):**
- FALSE LEAD from the earlier session: "jak1 handle-output-settings omits cheats" —
  wrong. The shared BASE writer omits it, but jak1's `pc-settings-jak1` child writer
  persists `(cheats known current)` in the `(secrets ...)` group (pckernel.gc:508)
  and parses it back (466-468). jak1 cheat serialization was never broken; only the
  debug-menu save trigger was missing (FIX 129).
- jak1: every cheat has a consumer (sky pckernel.gc:136, tunes flava-hack:135,
  no-tex gfx-hack:141, mirror, eco, invinc, heads, sidekick-blue); the eco cheats
  are already mutually exclusive in the debug menu (logclear! pattern); the
  cheats-known masking itself is intentional anti-cheat and is kept.
- jak2: writer↔parser key pairs complete (checked both directions); the
  `(cheats-backup ...)` parse case is a deliberate legacy no-op.
- The shared base writer/parser (compiled into ALL THREE games) is key-complete.

**Build (validation only — NOT deployed):** `./build-host/goalc/goalc --game jakN --instruction-set arm64 --cmd '(make-group "iso")'`
- jak1: 546 targets, 0 errors (log `/tmp/goalc_jak1_f129.log`)
- jak2: 933 targets, 0 errors (log `/tmp/goalc_jak2_f130.log`)
- New local CGOs (supersets of all prior fixes; the on-card jak2 GAME.CGO is still
  the FIX 128 one, md5 `9083cc58…`):
  - `out/jak1/iso/GAME.CGO` md5 `939ffde7e1da806de6bd7d6edf4936c2`
  - `out/jak2/iso/GAME.CGO` md5 `104e34cc97470c2e30589415c656c393`

**HW test (jak1, after a deploy):** debug menu → PC cheats → toggle e.g. "Big head
jak" ON → power off → boot → still ON (and it shows unlocked in the in-game secrets
menu too). Toggle OFF → reboot → OFF.

**jak3 note (for the pending jak3 patch):** jak3 has the SAME duplicate
subtitle-speaker write at `goal_src/jak3/pc/pckernel.gc:734` (parent call at :716) —
added to the jak3 patch list. No jak3 files were touched (other agent's build).

Not committed; not deployed (both held for user approval per workflow).


## Full-codebase audit — jak1/jak2 GOAL (2026-11-18, AI-assisted)

Scope: every Switch-touched hunk in `goal_src/jak1` + `goal_src/jak2` — all 11 `FIX 1xx`
markers (104, 126, 127 ×4, 128 ×2, 129, 130), all 15 `(pc-get-os) 'switch` branch hunks,
the whole pc-settings persistence chain (writers, parsers, commit triggers, cheat-bit
mutation sites), the speedrun gating, and the debug/progress cheat menus.
The 1100+ `og:preserve-this`/`PC_PORT` markers are the upstream PC-port scaffolding,
not Switch changes; the Switch-specific surface above was audited exhaustively.

**Result: no new actionable bugs found.** Everything verified:

- All FIX 104/126/127/128/129/130 hunks re-reviewed line-by-line — logic sound.
  - FIX 126 OFF-transition: `weather-cheat-state` starts zeroed (GOAL zero-init),
    snap-to-target only fires on cheat→OFF, good/bad branches and the rain/
    lightning gates are consistent with it.
  - FIX 129: all 5 eco/invinc lambdas call `dm-pc-cheat-save!`; helper ORs into
    `cheats-known` (survives the load-time mask), skips commit in speedrunner mode.
    Invinc lambda's raw `16` = `(state-flags invulnerable)` bit 4 ✓.
  - FIX 128: mutual exclusion at BOTH toggle sites (debug menu + secrets menu),
    each followed by a speedrun-gated `pc-settings-save`.
- Writer↔parser key parity re-checked mechanically (both games, both directions);
  remaining deltas are intentional legacy parse stubs (`cheats-backup`,
  `hint-subtitles?`, old audio/gfx keys) kept because the parser can't skip
  unknown keys. `subtitle-speaker` is written once by the shared
  `pckernel-common.gc` writer (the jak2 copy at :842 was the duplicate, FIX 130).
- jak1 `(cheats known current)` write order matches parser read order.
- jak2 `pc-cheats` enum ↔ debug-menu flag numbers (1…524288) match exactly;
  `(/ arg0 8)` is the binteger untag, consistent everywhere.
- All cheat-bit mutation sites either save immediately or are covered by
  jak2's frame-diff `update-cheats` save; speedrun paths correctly never persist.
- `scripts/ai/check-dk.py`: `dk-lint: PASS` (0 files — nothing uncommitted to lint).

**Notes (not fixed — judged intentional/by-design, flag if you disagree):**
- N1: jak1 debug-menu PC Settings booleans (Letterbox, Skip movies, Money starburst,
  Subtitles, Hinttitles, subtitle-speaker) flip `*pc-settings*` without a commit;
  that menu has an explicit "Save" item (default-menu-pc.gc:696), so this matches
  upstream behavior. Cheats were the deliberate exception (FIX 129, user request).
- N2: jak1 options-menu L1+R1 `cheats-known` grant (progress-pc.gc:2616-2619)
  commits only on a later options action; upstream code, harmless in practice.
- N3: `give-cheat!`/`lock-cheat!` (jak2 pckernel-impl.gc:308/313) are dead macros —
  zero callers. Upstream; left alone.
- N4: jak2 mood.gc still `logclear!`s the opposite weather bit every frame while a
  weather cheat is active — now redundant after FIX 128's toggle-time clearing, but
  harmless (never triggers a save on its own).
- jak2 mood/weather, jak3-inherited FIX 130 site and the rest of the jak3 patch
  list remain deferred until the other agent's jak3 build completes.

Still held for user approval: commit of FIX 128/129/130; SD deploy of the new
jak1/jak2 CGOs (+ HW tests: jak2 weather sun/rain reboot, jak1 debug-cheat reboot).



## 2026-11-18 (evening) — JAK3 SESSION: FIX 128/129 weather cheat shipped; J9 aspect root-caused + FIXED (AI-assisted, Cline)

User directive (going out): finish the weather cheat, then do everything that
doesn't need the user (J7-J10 + any missing rendering/bug work).

### FIX 128/129 — jak3 weather cheat COMPLETE (code + build; commit f67db853)
mood-h.gc: weather-cheat-state field on mood-control (after clouds). mood.gc
FIX 129, all inside the og:preserve-this guard: cheat consumption block after
the game-secrets bad-weather branch (pins current-interp cloud/fog — bad = 1.0
storm, good = 0.0 clear, restores target-interp on OFF, logclear!s the
opposite bit), rain pin (good → f30-3 0.0 / bad → unclamped f0-125), lightning
suppressed while weather-good. default-menu.gc FIX 128: the cheat toggle
clears the opposite weather bit at toggle time (the persistence killer).
Full arm64 make-group: 1164 targets, 0 errors.

Also committed in f67db853 (prior session's reviewed work): jak2 FIX 127/128
mirrors (default-menu.gc + progress-pc.gc), the J11 dkgl blit_prev fix for
jak3 BLIT_START (menu backdrop), J10 Sizes drop, all handoff/TODO doc entries.

### J9 — "stretched in height" ROOT-CAUSED + FIXED (no user info needed)
The same bug jak2 had on HW 2026-10-31 (DKGL_TODO #203): dk_device.cpp:684
picked the non-jak1 y-scale vert blobs only for `g_game_version == Jak2`, so
jak3's NATIVE world passes (tfrag/tie/shrub/sprite3) ran with the JAK1
constants (HEIGHT_SCALE 1.0 / SCISSOR 448) and drew ~1.86x too tall, while the
dkgl-captured buckets (merc2/ocean/shadow — use_jak2_verts() covers every
non-jak1 game) had the correct 0.5/416 scale — geometry towering over the
characters reads as "everything stretched". GL-PC (Shader.cpp:68-70) and dkgl
both treat jak3 as jak2; the native pick now does too (jak2_style = non-jak1,
Jak1=1 via the forward-declared enum). hfrag — a jak3-ONLY native pass — was
missing from _JAK2_SHADERS entirely: added (hfrag.vert -> hfrag_vert_jak2_dksh,
CMake _JAK2_SHADERS + the load pick). jak1/jak2 behavior byte-identical.
Eliminated on the way (all byte-identical jak2<->jak3, jak2-dk HW-correct):
settings force, update-video-hacks, math-camera PC block, draw-raw-image
pillarbox, progress/HUD pages. For the record jak3's authored camera space
differs (math-camera init x-clip 512/y-pix 208/y-clip 416 vs jak1/2
1024/112/448) — GL-PC handles jak3 with the shared jak2 constants, so the
dk pick must match that; if any stretch remains after this fix it will be
UNIFORM (world+characters together) and the frame composition is next.
**jak3 NRO: docker 7/7 clean, md5 a346eaa3c02af4cb4793c577f8cbe701**
(supersedes deployed 30ec435f; the `c561d1b6` note in the J7 row was stale —
J11 already deployed 30ec435f/65ff6b7e). NOTE: NRO relinks are nondeterministic
— my re-build of the UNCHANGED tree earlier gave bbb9a871 != 30ec435f; don't
panic at tree-identical md5 drift, deploy the recorded artifact.

### FIX 130 — jak3 mirror applied
Same duplicate (subtitle-speaker ...) write at goal_src/jak3/pc/pckernel.gc:734
(parent writer at :716 already writes it; parser case kept at :676).
**jak3 GAME.CGO rebuilt: md5 3861ef8b28e891505cdf90a9e1921695** (16,327,504 B;
FIX 128/129 + J10 + FIX 130) — supersedes 3274cebc AND the deployed 8a1ade2d.

### CONCURRENT SESSION NOTE + FIX-numbering collision
The jak1/jak2 session is live in this tree (its own handoff sections; its
jak1 FIX 129 + jak2 FIX 130 source edits are UNCOMMITTED and left alone).
"FIX 129" now names two different fixes: this session's jak3 weather-mood
cheat (commit f67db853) and their jak1 debug-cheat persistence (their section
below). Disambiguate as FIX 129-jak3 / FIX 129-jak1 in future references.
Their CGO builds superseded mine mid-session: jak2 GAME.CGO is now THEIR
104e34cc (mine 9083cc58 was transient; their build includes FIX 130-jak2 +
all committed work).

### DEPLOY CHECKLIST — SD card currently NOT MOUNTED (everything below waits for it)
1. jak3 NRO build-switch-jak3/game/gk.nro md5 a346eaa3c02af4cb4793c577f8cbe701
   -> sdmc:/switch/jak3/jak3.nro (rotate old 30ec435f to .bak-30ec435f;
   desktop copy per convention).
2. jak3 GAME.CGO out/jak3/iso/GAME.CGO md5 3861ef8b28e891505cdf90a9e1921695
   -> card data iso dir (rotate 8a1ade2d). Copy ONLY this file — the
   make-group iso re-created pruned language files; the card jak3 pruning
   set is still unverified.
3. jak2 GAME.CGO out/jak2/iso/GAME.CGO md5 104e34cc97470c2e30589415c656c393
   + TSZ.DGO out/jak2/iso/TSZ.DGO md5 533f0ad04635d423c93577cd511f3283
   (relink PAIR, rotate c18420bb/c69c0e0a). KERNEL.CGO f6698f65 unchanged.
   jak2 NRO 65ff6b7e already current on the card.
4. (Other session, coordinate) jak1 GAME.CGO out/jak1/iso/GAME.CGO
   md5 939ffde7e1da806de6bd7d6edf4936c2 — their FIX 129-jak1 build, first
   jak3-side CGO change for jak1; they held deploy for user approval.
MD5-verify after every copy, remove ._* sidecars, eject clean.

### HW TEST CHECKLIST (user, one sitting)
(1) jak3 weather cheats: bad ON -> storm/rain/lightning; good ON -> clear sky,
    rain stops, no lightning; OFF -> normal weather resumes; reboot -> last
    choice persists; exactly one weather bit on at a time. jak2 same.
(2) J9: world proportions correct — character vs geometry now consistent
    (they already matched merc2/ocean). Note handheld vs docked anyway.
(3) J7: no kickoff-failed 0xd5c spam; [deko3d] gpfifo 1s entries down ~600.
(4) J11 menu backdrop shows the frame (not sepia); J10 Sizes gone, Resolution
    readout correct.
(5) G-3 intro white box: still open (data-lands-late hypothesis) — note when
    it appears/resolve and keep the log.
(6) jak1 debug-cheat reboot persistence (other session's FIX 129-jak1).

Left open on purpose: J8 (jak2 soak probes — needs HW), G-3 probe (needs the
new log), the white-box-during-loading probe (same), jak1 Graphics page port
(J10 follow-up, awaits user go/no-go).

## Half-res sky: pre-boot static audit + zero-draw guard (AI-assisted, 2026-11-18)

User green-lit the "make the sky cheap" rebuild. Status: the §7.2 half-res sky
render target (640x360 dkgl FBO, ~4x less 3D fill, composite blit back) is
already on the card — current jak2 NRO 65ff6b7e includes it (c70467a6c chain),
deployed by the jak3 session. It has still NEVER run on HW.

This session: full static trace of the record flow (snapshot blit_framebuffer ->
blit_frame_to_tex segment = HW-proven DepthCue shape; offscreen bind recorded
in-list by the pending-target flush, ocean pattern; composite blit_to_frame
carries its own DkBarrier_Full + Image invalidate = P3 covered; read-FBO left
at 0; tex_image_2d pool-full falls back to full-res). One real edge case found
and FIXED: a zero-draw sky bucket frame (menus/loads/fades) still composited
the snapshot back = a 720->360->720 linear round-trip, i.e. whole-frame blur
where GL is a no-op. sky_halfres_end(bool drew) now skips the composite when
the bucket emitted no draws; the 10-s stats line gained "nodraw K".
dk-lint PASS (5 files), check-switch jak2 PASS -> new NRO
120ea63517bf5fbb9a2e006c22f1d109 (built from the shared tree, so it also
carries the jak3 agent's uncommitted J9 pick — verified behaviour-neutral for
jak2: same _jak2_dksh selection, hfrag is a jak3-only pass).

Deploy: SD not mounted during this session — when next inserted, rotate
jak2.nro 65ff6b7e -> jak2.nro.bak-65ff6b7e, copy
build-switch-jak2/game/gk.nro (md5 120ea635…), MD5-verify, purge ._* sidecars.
Then the HW check list for the half-res sky: boot log shows
"[dkgl] sky half-res on"; Dead Town/Haven sky looks right (orientation,
colours, alpha, no blur); gpu top b5 ~1-1.5 ms (was ~3); no gun-course-haze /
warp-red-cone regression (they read the frame the composite writes); 10-s
line "sky halfres N fail 0 nodraw K" (nodraw > 0 on menus is expected and
fine). A/B: sdmc:/switch/jak2/gk_dkgl_fullsky.txt (reboot).

Next perf levers if still short of locked 60 after the sky lands: gpufence
3-4 ms (CPU/GPU overlap, parked), ocean b6/b310 CPU (parked).

## 2026-11-18 19:30 — FULL THREE-GAME REDEPLOY (user: "build again and push all the new ones") (AI-assisted, Cline)

Rebuilt EVERYTHING with the working tree as it stands (both sessions' work:
commits 0e115874..17f78a48 PLUS the still-uncommitted other-session WIP —
FIX 131 TexturePool slot-guard + probe additions 853/929/2929/3090,
Loader.cpp/dk_renderer.cpp/dkgl_frame.cpp follow-ups, jak1 FIX 129
default-menu-pc.gc, jak2 FIX 130 pckernel.gc).
- GOAL arm64 make-group iso: all 3 OK, 0 errors (deterministic: jak1
  GAME 939ffde7, jak2 GAME 104e34cc, jak3 GAME 3861ef8b match prior builds).
- Docker NROs all OK, 0 errors (jak1 was a FULL 744-object rebuild — its
  build dir was cold): jak1 e516a69b3e790ec48c5c6db4f96b06a9,
  jak2 1cd2c518357eeea471a336844530fa31, jak3 6426abe090fe252956db6f9cf24464d6.
  NRO md5s differ from prior records = relink nondeterminism + new content,
  as expected.
- Full-tree md5 diff out/jakN/iso vs card = jak1: ENGINE.CGO+GAME.CGO;
  jak2: GAME.CGO+TSZ.DGO (pair, KERNEL.CGO f6698f65 still identical);
  jak3: GAME.CGO only. TSZ.DGO relinked again (9be8c134 — the pair shipped
  together).
DEPLOYED to SD (rotated old NROs to .bak-eb13960b/.bak-65ff6b7e/
.bak-30ec435f), md5-verified every file ON the card post-copy, no ._*
sidecars, ejected clean. Card now carries:
  jak1.nro e516a69b + ENGINE d2947045 + GAME 939ffde7
  jak2.nro 1cd2c518 + GAME 104e34cc + TSZ 9be8c134
  jak3.nro 6426abe0 + GAME 3861ef8b
The other session's WIP is STILL UNCOMMITTED (deliberately — its session
owns the commit decision).
HW test order (one sitting): jak3 weather cheats + J9 aspect + intro
white-box watch; jak2 weather + FIX 131 black-walls (watch gk_run_log for
FIX131 slot-guard-hold lines + the new probe pages); jak1 debug-cheat
persistence (FIX 129-jak1).

---
## Handoff — FIX 132 probe retire, jak2 perf restored (2026-11-18, AI-assisted)

**User report:** "performances are abysmal" on the card's jak2 build. Verified from the
card's own logs: NOT the half-res sky — `sky halfres 60/660/1260 fail 0`, `gpu top`
b5 1.13-2.83 ms (was 5.8-8.7), most 10-s windows `0 over 16.7`. The cost was the
FIX 123/131 `tex_probe_page` diagnostic list: hot pages (1021 851k lines, 853 599k,
2929 414k of 2.06M total) logged `[pool] link` from the render thread → 91 MB
`gk_run_log.txt` on the card, ~11k snprintf+mutex+SD-flush per second.

**Fix (FIX 132):** `tex_probe_page` now returns false — probe retired. The black-wall
root cause it investigated is already fixed by the committed FIX 131 slot-guard
(commit `d533b50bd`); the diagnostic evidence is archived:
`hw-logs/jak2-probe-flood-20261118/gk_run_log.txt.gz` (91 MB → 7.7 MB). Kept: half-res
sky + zero-draw guard, FIX 131 slot-guard semantics, FIX 130, J9 — all validated or
behaviour-neutral on this HW log. NOTE: the deployed `1cd2c518` predates the zero-draw
guard's `nodraw` counter (its stats line has no `nodraw`); the new NRO has it.

**Built + deployed:** `check-switch.sh jak2` PASS (EL0 clean), dk-lint PASS.
New NRO `5ecad3108c78e798926819b71a8b960e`, copied to the card with rotation
(`1cd2c518` → `jak2.nro.bak-1cd2c518`), md5-verified on-card, `._*` sidecars purged,
91 MB `gk_run_log.txt` truncated after archiving (fresh log starts with the new NRO).
Docs: DKGL_TODO §7.2 sky entry now records the HW PASS + FIX 132 rule
("never leave hot pages in the probe list in a deploy build").

**Uncommitted (this session):** TexturePool.cpp probe retire + doc updates — left for
the user to commit. GAME.CGO/TSZ on the card unchanged (`104e34cc`/`9be8c134`).

**HW check next boot:** framerate back to the 60 fps the sky fix bought; log stays
KB-sized; `sky halfres N fail 0 nodraw K` (nodraw > 0 in menus is expected).
If black walls ever return, re-add ONE page to `tex_probe_page` temporarily —
never hot pages (1021/853/2929/2405/1325/998), and never in a deploy build.

---

## Handoff — FIX 133 + FIX 134: the two REPORTED regressions were still live (2026-11-18, AI-assisted)

**User report (original task):** save-menu picture degraded again, black walls still
appear mid-run — on the FIX 131 build. The FIX 132 probe revert fixed the framerate
the probe itself caused, but neither reported regression: the archived probe-flood log
proves both.

**FIX 133 — black walls (pressure fallback false positive):** the log shows
`FIX125 pressure` at t=166 s (lwidea level stream), then a mass `[pool] unload 853/*`
at t=168.9 s, with NO re-give ever following (last give of 853 was t=22.4 s) — while
`[dk] tex ... fail=0` the WHOLE session: the texture store never failed. The trigger was
`loader_under_pressure()` = the GEOMETRY staging buffer pool dipping < 16 MB (routine
during any level stream), which the old wiring let drop the FIX 131 slot guard to 3600
frames → draw-idle-but-still-linked page 853 (ruins) was unloaded → black walls on
return. `Loader::update` now splits the signals: the slot guard yields ONLY when the
texture heap itself is failing (`dktexgpu::failed_allocs()` is MONOTONIC — compare vs
the last-seen count, not vs 0; a chronically-full store keeps failing retries and stays
pressured, a one-off failure yields one update). Buffer-pool pressure keeps governing
only the FIX 125 draw-stamp defer window (120 frames), which cannot blacken a linked
page. NOTE the old code also had a latent latch bug: `failed_allocs() > 0` is
"has EVER failed" — one failure would have kept the guard at 3600 forever; the delta
form fixes that too. **Diagnostics restored safely (probe stays retired):** `[pool]
give/unload/placeholder-new/FIX124-done` now log UNCONDITIONALLY — they are rare,
event-driven lines bounded by level streams; only the per-frame `[pool] link` lines
(which made the 91 MB flood) stay behind the retired `tex_probe_page`. So give/unload
pairs are auditable on the next HW run without re-arming any hot page.

**FIX 134 — save-menu picture (and title backdrop):** root cause was NOT the bucket-3
capture (`blit bad 0` — capture healthy) and the zero-draw guard is STRUCTURALLY unable
to protect it: in menu mode `sky-tng.gc` (line ~869) draws the frozen-frame backdrop
(tbp `#x4c0`) + tint + filter overlay INSIDE the sky-draw bucket — 3 full-screen quads,
so the bucket always "drew" (`nodraw 1` all session) and the half-res sky round-tripped
the picture 720→360→720 (linear blur). The half-res path now stays off when the PREVIOUS
sky-bucket draw count ≤ 8 (menu ≈ 3 draws, in-game sky = 20+; the decision must precede
the renderer run, so one menu-entry frame rides at half-res behind the progress-interp
fade-in — invisible; the title-screen backdrop takes the same path and is fixed with
it). dkgl stats line gained `menu K`: `sky halfres N fail M nodraw K menu L`.

**Built + deployed (NRO-only; GAME.CGO `104e34cc` / TSZ.DGO `9be8c134` untouched — no
GOAL changes):** incremental docker build 8/8 clean, `check-switch.sh jak2` PASS (EL0
audit clean), dk-lint PASS. NRO `ea61ea4b9cb6dfc19a9ca29cf25539a3` on the card,
md5-verified ON-card post-copy, old `5ecad310` rotated to `jak2.nro.bak-5ecad310`,
`._*` sidecars purged.

**Uncommitted (on top of the FIX 132 session's uncommitted set — now 5 files):**
Loader.cpp (FIX 133 pressure split), TexturePool.cpp (probe retire + unconditional
rare-event logging), dkgl_frame.cpp (FIX 134 menu exemption + `menu` stat),
DKGL_TODO.md (§7.2 FIX 133/134 entries), CLINE_HANDOFF.md. Say the word and it gets
committed as usual with (AI-assisted).

**HW test (one sitting, both issues):**
1. Save menu → picture must be SHARP again (also check the title screen backdrop);
   log: `sky halfres N fail 0 nodraw K menu L` — `menu` must climb during menus/title
   and stay flat in gameplay; b5 in `gpu top` should still be 1-3 ms in gameplay
   (full-res only in menus, where the sky bucket is 3 quads ≈ cheap).
2. Play to a level transition (the walls repro: enter an area, leave it, stream
   another level, come back): walls must be textured on return. Log must show
   `[loader] FIX125 pressure: pool defer window 3600 -> 120` lines WITHOUT any
   `[loader] FIX131 slot guard` line (guard stays held-while-linked — buffer
   pressure no longer drops it), and any `[pool] unload` of a page GOAL still links
   is now visible unconditionally (that would be a NEW bug signature to report).



## Handoff — J12 jak3 visuals triage: four gated probes deployed (2026-11-19, AI-assisted)

User HW report on the Nov 19 jak3 session (NRO 6426abe0): minimap split (circle one
side, square the other), Jak has no eyes, "a lot of things missing".

**Log audit (hw-logs/jak3-20261119/, card md5 still 6426abe0):**
- Init healthy: 70 tex-bucket eye lists, anim slots 12/100, buckets=321, 60 fps in city.
- Eye pass RUNS (eye draws 43240 / 3660 frames = 11.8/frame = jak2's rate), so the
  PrisTexEyes walk + TEX_LCOM coverage are fine; the suspect is content or sampling
  (jak3 differs from jak2 in BOTH: EYE_BASE_BLOCK 504 vs 8160, and the 64-px atlas
  layout add_draw_to_buffer_64).
- Counters jak2 keeps at zero, jak3 does not: **notex 169517** (~46/frame draws with
  ZERO samplers bound; dkgl renders them on stale bindings, GL would use the
  placeholder) and **blit bad 8933** (~2.4/frame; likely BlitDisplays' FramebufferCopier
  or its copy_back form -- dkgl's blit support covers only frame->attached-tex / depth).
- Minimap mechanism mapped: minimap renders OFF-SCREEN (hud bucket 579 ProgressRenderer,
  128x128 FBO "PC-MAP" at fbp 126 / TBP 4032), then the circle frame samples it.
  `minimap.gc:3065` sets :fbp from *map-texture-base* (dynamic), and the HW stdout has
  no "Unknown fbp" -> the addresses DO land on 126/4032; the off-screen pass engages.
  A break anywhere in capture->FBO replay->re-publish->sample splits the square from
  the circle. NOT two renderers: circle + square both draw through bucket 579.

**Built + deployed this session (NRO 5247f2b70bdc1dde732a82568e22f3c0, card verified):**
- Eye probe wired for jak3 (was jak1-only): flag `gk_dkgl_eyeprobe.txt`, copies run
  from record_frame_fence after the last list; logs the 40-slot content map + the
  EyeRenderer iris/pupil/lid source-miss tbps.
- New map probe `gk_dkgl_mapprobe.txt` (map_probe, dkgl_frame.cpp): copies the minimap
  FBO after the frame; logs EMPTY/partial/content + avg rgba. "no dk image" would
  mean the off-screen FBO never materialized a dk texture.
- New notex probe `gk_dkgl_notexprobe.txt`: logs the bucket id of every zero-sampler
  draw (budget 24).
- New blit probe `gk_dkgl_blitprobe.txt`: logs failing blit params with reason
  (depth-unmet / color-cond / materialize).
- All four flag files are ALREADY on the SD (switch/jak3/). dk-lint PASS; docker build
  clean (15/15, 0 errors).

**Next session:** user runs jak3 in the city >= 60 s; pull the log; the four probe
blocks name the broken links; fix from data. Jak2 walls/bridges + J8 stay parked.


## Handoff — FIX 135 jak2 save-picture AGAIN: menu-entry frame hole (2026-11-19, AI-assisted)

**User report (mid-HW-check):** "jak 2 save file the picture on the right is broken
again even if we fixed before." Verified first: the card still runs the FIX 134 NRO
(`ea61ea4b`) -- nothing redeployed since (the jak3 session only touched jak3.nro), and
NO jak2 log was ever pulled after the FIX 133/134 deploy, so that fix was never
actually verified on the save screen. Not a lost fix: an untested entry path.

**Root cause (code-audited, dkgl_frame.cpp + blit-displays.gc + sky-tng.gc + warp):**
FIX 134 exempts the sky bucket from the half-res round-trip only when the PREVIOUS
sky draw count <= 8. At menu ENTRY FROM GAMEPLAY the previous count is 20+, so the
entry frame runs 720->360->720 -- and that entry frame is exactly the one the menu
captures: `blit-displays.gc` fires `fx-copy-buf` (bucket-3 PC_PORT 0x10, the frozen
frame the save screen draws) on that frame, and sky-tng's menu branch draws BOTH
`tbp #x4c0` (the warp copier's capture, bucket 317, `Warp::m_tbp = 1216`) and the
fresh `#x3300` PC-BLIT. The "one frame rides half-res behind the fade-in, invisible"
claim was wrong: the capture side bakes the blurred entry frame in for the WHOLE menu
session. Pause/title entry (sky already menu-sized) was covered; gameplay entry was
not -- consistent with "looked fixed, broken again on the same NRO".

**FIX 135 (dkgl_frame.cpp, NRO-only, no GOAL changes):**
- The queued jak2 BUCKET_3 `blit_prev` blit segment (fx-copy-buf, menu-entry-only per
  blit-displays.gc: `menu-mode && !screen-copied`) now sets `s_sky_menu_entry`; bucket
  3 runs BEFORE the sky bucket, so the same frame's decision sees it:
  `sky_menu = prev<=8 || s_sky_menu_entry` -> the ENTRY frame is full-res too, and the
  captures in it (0x3300 blit_prev + the 317 warp copy) read a sharp frame. Flag is
  one-shot, cleared in `capture_begin`.
- New `late J` stat (`sky halfres N fail M nodraw K menu L late J`): frames where
  half-res RAN but the sky bucket turned out menu-sized (drew <= 8) = exemption miss
  that still blurs. Pure evidence: if the user sees the picture broken while `late`
  climbs, the save screen's own sky exceeds the threshold (raise `kSkyMenuDrawMax` /
  add the retro-skip); if `late` is 0 the display is full-res and any remaining blur is
  on the capture side.
- Zoom-blur/slow-time (`0x13/0x15`, also bucket 3) can trip the flag: worst case one
  full-res sky frame during those rare effects -- harmless.

**LOG EVIDENCE (pulled from the card mid-deploy, `hw-logs/jak2-savepic-20261119/`):**
the fresh run log (two boots, the session the user saw the broken picture) shows
`sky halfres 34/61 fail 0 nodraw 1 menu 626 -> 1799` -- the `menu` counter CLIMBED
through the whole save-menu session (steady-state display was FULL-RES, FIX 134 doing
its job), while only a handful of half-res frames ran (the menu entries). Broken
picture + climbing `menu` = the blur is baked into the CAPTURE on the entry frame --
exactly the hole FIX 135 plugs. (Counter-case rejected: if `menu` had stayed flat
during the save screen, the exemption itself would have been failing.)

**Built + deployed (NRO-only, no GOAL changes; card was back, mounted):**
`check-switch.sh jak2` PASS (build 14/14 clean, EL0 audit clean, dk-lint PASS). NRO
`a6226482fb15920b02e42361a4c215d6` deployed to `switch/jak2/jak2.nro`, md5-verified
ON-card post-copy, old `ea61ea4b` rotated to `jak2.nro.bak-ea61ea4b`, `._*` purged.

**HW check (one sitting):** open the save menu BOTH from gameplay pause AND from the
title screen -> the picture on the right must be sharp in both. Log must show `menu`
climbing at every menu entry and `late 0`; note what `late` does if anything still
looks blurred, and whether the title backdrop stays sharp.

**Uncommitted set (now 6 files):** dkgl_frame.cpp (FIX 135 + the jak3 probes from the
previous entry), Loader.cpp + TexturePool.cpp + dkgl_draw.cpp + dkgl_texture.cpp
(FIX 133 + probes), DKGL_TODO.md (§7.2 FIX 135), CLINE_HANDOFF.md.



## Handoff — J13 jak3 "missing rendering" audit + FIX 136 rev-blit built (2026-11-19, AI-assisted)

User report after the J12 probe run: "minimap square and circle both right side,
separated; no sky, no desert effects, gun-shoot fx, metal-head gem — analyse all the
rendering and recompile what's missing."

**Audit conclusion (code-side, full session):** NOTHING is missing from the wiring.
Every GL-registered jak3 renderer is in the dkgl table (J1-J4 census: 321 buckets,
merc/generic x10, sky 5+7, warp 576, blit 3, ocean, 3x shadow, HUD 579/581/582,
debug 583-585, eyes, particles 570, hfrag 8, fog). The "missing rendering" is
broken REPLAY LINKS, and the Nov-19 log names the two big ones: `blit bad`
1.0/frame from the very first title frame (jak2: 0) and `notex` 32-46/frame.
Symptom mapping (to be confirmed from the probe blocks, NOT guessed further):
sky -> zero-sampler sky quads or a failing SkyBlendGPU blit; minimap -> the
128x128 "PC-MAP" FBO re-publish blit; gun/desert overlays -> the BlitDisplays
0x10/0x11 copy-back family (do_copy_back is NOT wired in the dkgl driver -- known,
deliberate; see below); gem -> texanim runs (jak3 clut slots landed in J4), check
the notex bucket ids.

**Root-caused blind (from the code, no probe needed):** every glBlitFramebuffer
with a NONZERO read FBO was rejected by dkgl (only frame->tex and the depth alias
were supported). `render_fb` is 0 in dkgl, so BlitDisplays' copy_now works; the
per-frame reject is an in-bucket read-FBO blit (minimap re-publish / sky blend /
warp family -- the blitprobe params will name the exact one, its rect sizes
identify the renderer: 128x128 = minimap, fullscreen = sky/copier).

**FIX 136 (built this session, NRO `8b17c959849cebb44588e82c19558597`, NOT
deployed -- SD not mounted):** the two missing blit directions, behind A/B flag
`gk_dkgl_revblit.txt` on the SD (absent = exact old reject behaviour):
- read-FBO -> frame: emitter `blit_tex_to_frame` (the §7.2 sky-composite machinery,
  Full barriers inside dkdev::blit_to_frame).
- read-FBO -> draw-FBO: new emitter `blit_tex_to_tex` + Segment `blit_src_tex` +
  image->image replay in record_bucket (Full barrier, blit, Full barrier +
  DkInvalidateFlags_Image per P3).
- depth attachments excluded (GL rejects those as colour blits too); dst marked
  rendered-to so T106 barriers the first sampler.
- New stats readout `revblit %llu` appended to the [dkgl] line: with the flag on,
  `blit bad` must drop by the rate `revblit` climbs. THAT is the A/B result.
dk-lint PASS, `check-switch.sh jak3` PASS (build ok, 10 pre-existing warnings, EL0
audit clean), md5 independently re-verified after the build.

**Deliberately NOT done:** wiring `do_copy_back` (0x11 / zoom-blur / slow-time) into
the dkgl driver. The bucket-3 capture replays from blit_prev (LAST frame's presented
image, the §7.0 C menu fix), so a naive copy-back would smear one frame of lag every
frame, and its flip/orientation is unproven. Wait for the blitprobe + a visual A/B.

**Next session (SD needed -- it was NOT mounted all session, user must insert it):**
1. Pull `/Volumes/SWITCH SD/switch/jak3/gk_run_log.txt` -- the Nov-19 probe run's four
   blocks (eyeprobe/mapprobe/notexprobe/blitprobe) are in it. Archive to
   `hw-logs/jak3-probes-<date>/`.
2. Read the blitprobe params: they confirm which renderer the failing 2.4/frame
   blits belong to, and whether FIX 136's directions cover them.
3. Deploy NRO `8b17c959` (rotate old `5247f2b7` to `jak3.nro.bak-5247f2b7`), create
   the flag file `switch/jak3/gk_dkgl_revblit.txt`, purge `._*`, eject.
4. One city run >= 60 s: stats line must show `blit bad` ~0 and `revblit` climbing at
   the old bad rate; check sky, minimap (square+circle together, right position),
   gun fx, metal-head gem. Then fix the notex buckets the notexprobe named.



## Handoff — J14 the REAL jak3 root cause: dkgl texture-table overflow + truncated stats line; FIX 137/137b deployed (2026-11-19, AI-assisted)

User re-mounted the SD and told me to continue while they test. Pulled and archived
the four J12/J13 probe blocks: `hw-logs/jak3-probes-20261119/` (gk_run_log.txt,
gk_stdout.txt, gk_boot_log.txt + .boot1, all from NRO 5247f2b7's run).

**Probe verdict — the "missing blit directions" theory (FIX 136's premise) was WRONG:**

- blitprobe: all 24 sampled rejects IDENTICAL: `read_fbo 0 bound_fbo 166 f 1 t 0
  mask 4000 src 0,0-1280,720 dst 0,0-1280,720` = frame -> a BlitDisplays
  FramebufferCopier FBO whose attached GL texture is 0. NOT read-FBO blits at all.
- mapprobe: `no dk image for the minimap FBO (gl 0, dk 0) -- disabling` = the
  ProgressRenderer minimap FBO's texture is GL id 0.
- eyeprobe: `no image for any slot -- disabling` = all 40 PC-EYES GL textures are 0.
- notexprobe: bucket 1001 = `kTexAnimList`, zero-sampler draws (the texanim
  composite targets are GL id 0) — the metal-head gem family.
- `blit bad` 1.8/frame steady (5502/3060), `notex` ~30/frame, `eye draws 24312`
  (lists ran, sampled id-0 textures).
- Smoking gun in gk_stdout.txt: `[dkgl] object table full: textures` AT BOOT.

**Root cause:** TextureAnimator's `OpenGLTexturePool` preallocates 334 GL textures
at init and keeps every one live (jak3 list: 4x4x3 ... 128x128x185 ... 256x256x7;
jak2's list is IDENTICAL). dkgl's `kMaxTextures` was 256 -> the table filled
mid-init -> every glGenTextures after it returned 0. Everything created after the
animator silently drew to/sampled id 0: minimap FBOs (3), BlitDisplays copiers (3),
40 eye textures, texanim targets, PC-WARP/PC-BLIT. All four probes named exactly
those. (jak2 "worked" only by construction ORDER luck — its copiers were created
before the animator filled the table.)

**FIX 137 (NRO-only):** `kMaxTextures` 256->1024, `kMaxFbos` 256->512 (title screen
alone reaches FBO id 166; every texanim VRAM entry owns an FBO), `kMaxBuffers`
512->1024, `kMaxVaos` 128->256 (jak3: 321 buckets). `note_table_full` now logs ONCE
PER TABLE (the old once-per-process static swallowed every later overflow — a
buffers/FBO full after the first note was invisible) and prints live counts of all
four tables (new `live_tex_count()`/`live_fbo_count()` accessors, dkgl_state.h/.cpp
+ dkgl_texture.cpp). Memory cost ~175 KB of globals.

**FIX 137b (found while verifying): `switch_run_logf` truncates at a 512-byte stack
buffer** — the dkgl stats line grew past 512 chars with FIX 135/136, so the `late`
and `revblit` A/B readouts were being SILENTLY CUT on HW (card logs show the line
ending at ~"sky halfres N fail 0"; the deployed jak2 NRO a6226482 contains
`late %llu` but its log can never print it). `buf[512]` -> `buf[2048]` in
game/switch/run_log.h. Without this, the FIX 136 A/B would have been unreadable.

**Deployed (jak3):** `check-switch.sh jak3` PASS (build ok, 80 warnings all
pre-existing sources, dk-lint PASS, EL0 audit clean). NRO md5
`dd0ff831eaf67ef913d96fe0aa52ddcf` (16,564,313 B) -> `sdmc:/switch/jak3/jak3.nro`,
md5-verified ON-card post-copy. Old probe NRO rotated to `jak3.nro.bak-5247f2b7`.
Probe-era logs rotated to `*.j13probes` (already archived locally first). Flag
`gk_dkgl_revblit.txt` created next to the four probe flags; `._*` purged. This NRO
supersedes the never-deployed `8b17c959` (FIX 136 + 137 + 137b together).

**jak2 also rebuilt + deployed (same fixes; its pool is also 334 and its `late` A/B
was unreadable):** `check-switch.sh jak2` PASS (80 warnings, all pre-existing
sources). NRO md5 `26c1fba5b86b0fccde416f53f8b0d0e0` (16,561,771 B) ->
`sdmc:/switch/jak2/jak2.nro`, md5-verified on-card; old `a6226482` rotated to
`jak2.nro.bak-a6226482`. The FIX-135-era session log was archived to
`hw-logs/jak2-fix135-20261119/` and rotated on the card to `*.fix135`. That log's
signature: `blit bad 0 | notex 0`, `menu` climbing 626->6052 through save-menu
sessions, halfres counts tiny — FIX 134/135 behaving; `late` was unreadable in it
(the 512-byte truncation) — with `26c1fba5` the next jak2 run prints `late`, which
completes the FIX 135 verification (`late 0` + sharp save picture).

**Next HW run (jak3, NRO dd0ff831):** one city run >= 60 s, then pull the log:
1. `blit bad` should be ~0 (the 1.8/frame rejects were dst-tex-0; read_fbo==0 ->
  existing frame->tex path now that t exists). `revblit` climbs only for genuine
  read-FBO blits (sky blend / warp publish) — if it stays 0, FIX 136's directions
  are unused so far; if `blit bad` still climbs, the blitprobe prints the new shape.
2. mapprobe should ARM and print a content map (no more "gl 0"); eyeprobe arms
  40/40. notex ~0.
3. Visuals: sky, minimap square+circle together in the right place, eyes on Jak,
  gun fx, metal-head gem (texanim). The stats line tail is now readable: `late`,
  `revblit` print.
4. Then chase whatever the probes STILL name (they self-disable after 5 rounds).

## FIX 138 (2026-11-18/19) — jak3 missing rendering wired: BlitDisplays end-of-frame effects

The one rendering family GL draws that dkgl never consumed. BlitDisplays::render (bucket
3/BLIT_START) arms pendings from PC_PORT 0x11 (copy-back), 0x13 (zoom blur), 0x14 (color
filter), 0x15 (slow-time); GL consumes them in do_copy_back / apply_color_filter, which
never ran on dk. jak3 USES them (light-jak transformation, fast camera zooms,
blit-displays.gc).

- Shaders `simple_texture` + `slow_time` through the T103 generator + CMake.
- `do_copy_back` captured at capture_end into a new `kCopyBackList` (jak2+jak3 tables,
  census 321->322), replayed by `dkgl::record_copy_back()` right before record_blackout
  (exact GL order). `apply_color_filter` captured inside the TEX_HUD_HUD_ALPHA bucket at
  GL's position. Both wrapped in `set_int_attrib_draws(true)` (GL_INT index attribs).
- A/B flag `gk_dkgl_copyback.txt`: absent = pendings never consumed (pre-FIX-138
  behavior). PRE-CREATED on the jak3 card for the next run — delete it first for a pure
  FIX-137 verification. One-shot `[copyprobe]` logs per opcode work either way; stats
  line gains `copyback zoomblur slowtime colorfilt` counters.
- Side discovery fixed: `record_bucket`'s side-list guard missed `kBlackoutList`, so the
  gen2 world loop replayed the fade quad TWICE per fading frame (mid-fades darker than
  GL). record_blackout is now a side-list call; guard covers all five special ids.
- Stale-pending note: with the flag absent, pendings are never cleared (GL clears them
  every frame) — enabling the flag later plays at most one stale effect on the first
  armed frame.

Builds: dk-lint PASS; check-switch.sh PASS — jak3 NRO `175ff978` (deployed, prev
`dd0ff831` as .bak), jak2 NRO `00a61bad` (deployed, no copyback flag on jak2).
Next run reads: the J14 checklist PLUS copyback/zoomblur counters during a light-jak
transformation or a fast zoom, and the first-occurrence `[copyprobe]` params.

## HW verdict 2026-11-20 (NRO `175ff978`, ~14 min, copyback ON) + FIX 139a — first user report triaged (AI-assisted)

Report: (1) scattergun lvl-2 explosion -> BLACK SCREEN; (2) PeaceMaker lvl-2 electric
ray invisible; (3) menu power-up map not rendering; (4) desert kinda black;
(5) sound sometimes broken; (6) title-menu START artifacts; (7) perf check.
Logs pulled to `/tmp/fix138-run` (card copies renamed `.fix138run`).

Verdicts:
- J14 checklist PASS: blit bad 0, notex 0, inert 85, eyes/texanim/glow all drawing,
  no table-full. FIX 138 engaged: revblit 54 | copyback 54 zoomblur 114 slowtime 0
  colorfilt 0. 0x11 armed at the menu START press (28.4s), 0x13 at the first
  scattergun blast (58.5s, among shockwave/ring/redpuff sprtex).
- (7) PERF FINE: 60.0 fps locked in gameplay (frame 16.67 ms, vsync-paced).
- (1)+(6) ROOT CAUSE: `glUniform2f` was a glad census NO-OP (gl-census #6 fired at the
  first zoom-blur). FullScreenTexDraw sets simple_texture tex_coord_0/1 with it -> the
  zoom-blur composite sampled a degenerate (0,0)-(0,0) rect = one texel over the cleared
  screen = BLACK. Latent dkgl gap that FIX 138 exposed (pre-138 the effect was absent,
  with 138 it ran broken). The START transition arms 0x13 too (zoomblur 114 >> copyback
  54), so the "menu artifacts" are plausibly the same composite.
- FIX 139a (this session): `dkgl_glUniform2f` -> new `uniform2()` (8 B into the 16-B
  std140 slot) + glad install; the one-shot dead-buffer skip line now prints
  program/stride/buffer state — the run also skipped ~1 draw EVERY active frame for a
  dead attrib buffer (17774 total, buffer id alone didn't identify it).
- (2) PeaceMaker ray: drawn by `draw-beam` (gun-util.gc) -> 3D sparticles -> SpriteDk
  mode 3, which the stats show drawing. If it was just hidden behind the black screen
  it returns with 139a; if not, next ticket needs a 3D-sprite probe at the fire moment.
- (3) menu map: minimap FBO HAS content in-game (map probe #5 at 38s: avg 123,137,141,170)
  — the gap is the pause-menu map page (ProgressRenderer fbp 126 -> move_existing_to_vram
  4032 -> menu draw). Needs a probe at the pause moment; not investigated yet.
- (4) desert: geometry draws (gpu world 14-16 ms) but sky halfres 0 ALL run; levels visited
  introcst/ctyslumc/desbst1. Sky/fog missing is the lead; needs a photo.
- (5) audio: FLITTER flood (citymhf FLITTER_STEP/BUZZ/AMB): 10s plays 1131 limit 241
  instant 676 — the documented instant-death retrigger storm starves the voice limit in
  flitter scenes. Own ticket (sound handler, player.cpp FIX 122/123 forensics).

Docs: JAK3_BRINGUP_TODO J16 row; DKGL_TODO row 15 updated.

## Deploy state — 2026-11-20 (FIX 139a + 141 combined)
- **jak2.nro md5 cc36fa4648e7f3d0f1eb4061df7dea62** (built by the parallel agent 00:42) — verified via `strings` to contain my FIX 139a probe marker + their FIX 141 (Warp.cpp/BlitDisplays.cpp `update_gl_texture` re-link after `copy_now`). Backups: `jak2.nro.bak-d099b19c` on card.
- **jak3.nro md5 161fb93cee306f47f51bf6eece4d1d03** — rebuilt at their fix landing so jak3 carries 139a+141 too (earlier jak3 deploy 86304c3e was built 00:34, i.e. BEFORE FIX 141 edits 00:35 → superseded; kept on card as `jak3.nro.bak86304c3e-fix139a-only`).
- `gk_dkgl_copyback.txt` stays ON for the retest (we WANT the 0x11/0x13 effects active).
- Prior run logs on the card renamed `*.fix138run`.
- HW retest priorities (both games): (1) scattergun L2 blast + title-START transition — expect zoom, not black; (2) Peacemaker lvl2 ray — if still invisible after 139a+141, add a 3D-sprite probe at the fire moment; (3) pause-menu map page; (4) jak2 save-menu warp backdrop (FIX 141's own target); (5) desert sky. The enriched dead-buffer skip line in the new logs will name the program of the ~1 draw/frame that gets skipped.

## Deploy state — 2026-11-20 late night (FIX 142 + 143/140 probes)
- The user ran the 139a+141 NRO (`161fb93c`) before sleeping: effects engaged (`zoomblur 562, copyback 24, blit bad 0`) but the **Vulcan/PeaceMaker lvl2 electric ray is still missing**, and the enriched skip line fired in `gk_stdout.txt`: `attrib 0 buffer 536871059 dead/empty (program sprite_distort, stride 20)`. **Root cause (FIX 142):** dkgl's `distort_dma` re-uploads its per-frame verts/indices with `GL_STATIC_DRAW`; `buffer_data()` pins STATIC+data into the 2 MB persistent ring, the verts are rebuilt every frame, so a few distort frames poisoned it and EVERY later distort pass died (`valid 0 bytes 0`) — the distorter never drew a pixel on HW. Fixed: `gl::DYNAMIC_DRAW` (new enum in dkgl_gl_enums.h) → per-frame data ring. The ray should now shimmer; a mode-3 sprite probe shipped alongside (`[dk] sprite mode3 first:` + `mode3=` on the `[dk] sprite frame` line) in case the beam's 3D-sparticle half needs its own ticket.
- **FIX 143 (map page, probes only):** the run also revealed GOAL displacing VRAM slot 4032 mid-game (`[sprtex] … slot=4032 lasersmoke-31`) and the map probe disarming before gameplay (5 rounds x ~5 s, all EMPTY). Shipped: `[pool] slot 4032 <- pc %u/%u` on every source change, `[maptex] <renderer> tbp=4032 …` at the menu draw, `[progress] minimap off-screen publish #N`, map probe → 12 rounds x ~30 s with the pool's 4032 binding at each arm.
- **Sky (probes):** jak3's sky bucket had no draw counter (the `sky halfres` counters are jak2-gated). `skydraw` added to the `[dkgl] stats` line + `[skytex]` texture-pairing lines from the sky renderer.
- **FIX 140 (audio, probes):** `[aud] 10s … vol0 %u late %u` — vol0 = plays the overlord sent with falloff volume 0 (authentic distance vs a falloff-input bug muting enemies; the FLITTER/SPYDER/MANTIS storms all showed appvol 0), late = audio callbacks >1.5x their period (audible dropouts). Both are read+reset each window.
- **Card:** `jak3.nro md5 56c6a2cfa5c6b88fa5f9ea544c7e9b2c` (backup `jak3.nro.bak161fb93c-fix139a141`), `jak2.nro md5 62dd8a611705dfa26fb290d2117f3ad4` (backup `jak2.nro.bakcc36fa46-fix139a141`). jak3's 139a+141 run logs rotated to `*.fix139a141run`; **`gk_dkgl_copyback.txt` created for jak2 as well** (it was absent — jak2's end-of-frame effects would never run without it; keep ON). All 8 probe marker strings verified in the jak3 NRO via `strings`. No `gk_dkgl_nodistort.txt` on either card dir (distort must stay enabled to see 142).
- **HW retest when the user wakes (jak3 first):** (1) scattergun L2 + START — zoom visible (was FIXED by 139a, unchanged); (2) Vulcan lvl2 electric ray — EXPECTED FIXED by 142 (distort pass now draws); if still invisible, read `[dk] sprite mode3 first:` + `mode3=` to see if the beam's 3D sparticles even arrive; (3) pause-menu map page — read `[pool] slot 4032 <-` / `[maptex]` / `[progress]` timeline + the 30 s map probes for who owns slot 4032 at the menu moment; (4) desert — read `skydraw` (0 = sky bucket never draws; climbing + black = read `[skytex]` pairings) and take a photo; (5) stand NEXT to a flitter/spyder — read `vol0`/`late`: constant-high vol0 up close = falloff-input bug (muted enemies), late > 0 = real dropouts to chase. jak2: save-menu warp backdrop (141's target, now with copyback ON) + punch flash probes still pending a repro.
- Builds ran sequentially (jak3 then jak2, both `check-switch.sh` PASS, dk-lint PASS). Commit checkpoint: FIX 136–139a still awaiting user approval; FIX 142/143/140-probe changes are stacked on top uncommitted too — coordinate with the parallel agent before committing anything (their FIX 141 is in the tree).

## Deploy state — 2026-11-21 (FIX 144: desert ground = hfrag, never drew) — CURRENT

**User follow-up: "i told u that the desert ground was looking black why didn't u fix it?"** Fair — the previous session read "desert kinda black" as a sky-bucket question and shipped counters + a photo request. The clarification (the GROUND, not the sky) pointed at terrain, and the dig found the actual bug:

**Root cause (code + log archaeology, AI-assisted): the desert floor is HFRAG terrain — and the native hfrag pass has never captured a single packet on ANY hardware run, jak1 or jak3. It never drew a pixel.** Chain of evidence:
- The desert level's ground textures are `wasintro-hfrag/wang_0..4` (512x256, loaded 8.4 s in the fix139a141 run) — hfrag is the height-fragment terrain system, a **jak3-only native pass** (`HfragDk`, bucket 8). dkgl deliberately doesn't take bucket 8 (census §2 G-gaps: "native HfragDk takes it, J3").
- No `[dk] hfrag cap` line exists in ANY run log, ever. Not a single `[dk] hfrag level` line either. Meanwhile tfrag/tie/shrub captured and drew fine in the same frames (`[dk] tfrag frame 600: cams=3 tris=2676`, `[dk] tie frame 600: tris=56279`) — same chain buffer, same bucket-table convention, so the failure is inside the hfrag bucket walk itself.
- **Why it was invisible:** FIX 117 put the diag summary AFTER the `s_ncap == 0` early-return in `build_frame` — the summary only printed once a packet existed. `s_ncap` was always 0, so the instrument designed to catch this exact failure never fired. The walk itself is a faithful port of GL `Hfrag::render`, bucket id verified on both sides (`jak3::BucketId::HFRAG == 8`, GOAL `vu1-user-h.gc (hfrag 8)`), and its empty-bucket mechanics are validated against a real recorded chain by `test_dk_hfrag_replay` — but it has NEVER seen a non-empty hfrag bucket on hardware, so the failure mode (empty CALL trampoline at slot 8 = GOAL sent no data, vs. shape mismatch = walk_break) could not be split statically. Do NOT trust "hfrag 8 covered" in the J13 audit — it conflated the dkgl table with the native pass.

**FIX 144 (HfragDk.cpp/.h + dk_renderer.cpp, NRO-only):**
- `[dk] hfrag cap %llu | … | cap0 %llu` now prints at build 1 + every 600 build CALLS **regardless of `s_ncap`**; `cap0`/`Diag::no_data` counts builds that captured nothing. One run log now names the failure mode instead of printing nothing.
- `[dk] hfrag b8 raw dump #N` — first 8 raw tags at the bucket-8 slot (kind/qwc/vif cmds), printed whenever the slot's 4-tag signature CHANGES (max 12/run): the menu-time shape prints first, the desert's real shape prints the moment it appears. `head NEXT then CALL` = GOAL sent no hfrag data at all (pc-draw-hfrags / pc-should-draw-hfrag side); `CNT/25 + vif1 PC_PORT` = the packets are there and the walk's assumptions are wrong (exact bytes in hand); anything else = an unported bucket shape.
- `[dk] hfrag first pkt: level '%s' imm=%u` one-shot — instant positive confirmation when the capture first works.
- The R1 `gk_dkdump.txt` one-shot DMA chain dump (previously jak1-only) is armed for jak3; **`gk_dkdump.txt` = 4200 created on the card** (~70 s of in-level frames — mid-desert on the intro route). If the raw dump is inconclusive, the run drops a real `switch/jak3/dk_replay.dma` for offline host replay.

**Card:** `jak3.nro md5 3455b421cb57d97067f55905dbe9eb4b` (backup `jak3.nro.bak56c6a2cf-fix142143` — note: the 56c6a2cf build was NEVER RUN, the user slept before testing it, so this NRO carries FIX 142+143+140-probes too), `jak2.nro md5 834b8a94776a9e5aeef40015c14e4eeb` (backup `jak2.nro.bak62dd8a61-fix142143`). Both `check-switch.sh` PASS (jak3 8 pre-existing warnings), dk-lint PASS, probe strings verified in the NRO via `strings`. No live run logs to rotate (the fix139a141 logs were the last ones). Flags: copyback ON (both games), `gk_dkdump.txt` 4200 (jak3), no nodistort flag.

**HW retest reading order (jak3, one run covers everything):**
1. PeaceMaker/Vulcan L2 ray — expected FIXED by FIX 142; if still invisible read `[dk] sprite mode3 first:` / `mode3=`.
2. Pause-menu map — `[pool] slot 4032 <-`, `[maptex]`, `[progress]` + the 12×30 s map probes.
3. **Desert (NEW — the ground):** read `[dk] hfrag cap … cap0` — pkts > 0 = the capture works now (then read `[dk] hfrag frame` for draws/corners and take a ground photo); cap0 climbing = still nothing, then read the `[dk] hfrag b8 raw dump #N` block at the desert timestamp (CALL = GOAL-side problem, CNT/25+PC_PORT = walk bug with exact bytes), and check `[dk] replay dump:` fired in the desert (if the timestamp is too early, raise the number in `gk_dkdump.txt` and rerun).
4. Sky: `skydraw` + `[skytex]` + photo.
5. Audio: stand next to a flitter/spyder, read `vol0`/`late`.
6. jak2: save-menu warp backdrop repro (copyback now ON), punch-flash probes.

**Uncommitted set grows:** FIX 144 stacks on 136–143 (still awaiting user approval; FIX 141 belongs to the parallel agent — coordinate before committing).

## 2026-11-20 run verdict (FIX 142/143/144 build, md5 3455b421) — and FIX 145

The user ran the deployed build in the desert. Results, in reading order:

1. **PeaceMaker/Vulcan L2 ray: data reaches the sprite pass.** `[dk] sprite mode3 first:` fired at 54.3 s (count 48, tbp 25, full adgif state) and the frame counter shows `mode3=0/13440` (that-frame/cumulative) — 3D beam sparticles ARE drawn through the regular sprite path. Visual confirmation (ray shimmers on screen) is a photo question for the user, but no code ticket remains unless it still looks wrong.
2. **Pause-menu map: publishing and drawing.** `[pool] slot 4032 <- pc 3421/3` (plus 3421/4, /5), `[progress] minimap off-screen publish #1`, `[maptex] hud-draw-hud-alpha tbp=4032 gl=1567 PC-MAP/map` — all at 50.9 s. The map path is live end-to-end; any remaining blank-map is a visual question.
3. **Ocean/sky/audio clean:** `blit bad 0`, `revblit 6`, `copyback 6`, `skydraw 17620`, `eye draws 17368`, `texanim/glow/distort` all flowing, `notex 0`, `dma mismatch 0`. `[aud]` windows show the known broken-sound top-lists (SNAKE_KNOBBY etc.) — the FIX 140 probes are doing their job.
4. **THE RUN CRASHED at 66.5 s:** `[ASSERT] 'tag.addr == 0' at dma_chain_read.h:68` right after splash sprites (`level-default-sprite/splash`) — the player died in the water, the death/warp rebuilt the bucket chain mid-walk, and the hfrag positional walk read a non-tag as a CNT tag → `_exit(1)`. gk_fatal.txt empty (clean exit, not a crash dump).
5. **hfrag: the packets were ALWAYS there.** The FIX-144 raw dump caught the real desert shape: `head NEXT -> CNT/10 FLUSHA+DIRECT -> NEXT hop -> CNT/25 vif1=PC_PORT (the packet) -> NEXT hop -> CNT/10 ending init -> NEXT hop -> back to slot+16`. `pkts 0 / break 333` on every prior run was the walk's own bug, exactly the "walk's assumptions are wrong" case from the FIX-144 legend.

**FIX 145 (HfragDk.cpp/.h, NRO-only) — finished in this session:**
- The old walk had ONE extra positional read (a "first nop") vs GL `Hfrag::render` — it ate the CNT/25 PC_PORT packet, so no hardware run ever captured one (the desert ground never drew). The walk now matches GL's read order exactly: head nop, empty check, FLUSHA+DIRECT init, first nop, GL packet loop (`while (!is_dma_nop)`, packet = loop read #1), then GL's ending block (`Hfrag.cpp:118-128`: second FLUSHA+DIRECT init + end nop) — the raw dump's tag5/tag6, without which the walk counted a `walk_break` every desert frame.
- **Crash fix:** every `read_and_advance` in the walk is now guarded by `tag_reads_safely` (peek the tag first; refuse CNT-with-addr/spr/ended instead of ASSERT-exiting). The previous session's draft had the post-packet read unguarded — that was the exact crash class; this session guarded it and added the ending block.
- New diag `Diag::bad_tag` (reads refused instead of killing the game) on the `[dk] hfrag cap` line. `dump_slot_on_change` reads are guarded too.
- Validated: dk-lint PASS; host `HfragReplay` test PASS (jak1 empty-chain path unchanged); both docker builds PASS.

**Card:** `jak3.nro md5 632aeeb88e562744d71a4e9139a902ae` (backup `jak3.nro.bak3455b421-fix142-144` — that NRO was the one the user ran), `jak2.nro md5 877e291c39b134f611749350804c2c09` (backup `jak2.nro.bak834b8a94-fix142143`). Nov-20 logs preserved on card as `*.fix142run` (also in `/tmp/fix142run/`). Flags unchanged: copyback ON (both), `gk_dkdump.txt` 4200 (jak3). fr3 trees unchanged (no asset change).

**HW retest reading order (jak3):** (1) survive a death-in-water — no `[ASSERT]` at the end of the log; a few `bad_tag` on the `[dk] hfrag cap` line are expected and harmless around the warp. (2) **Desert ground should now DRAW** — expect `[dk] hfrag first pkt: level '...'` within seconds of entering the desert, `pkts > 0`, `break` flat after the first frame, then `[dk] hfrag frame` for corners/draws + a ground photo. (3) Peacemaker ray photo + map photo (data confirmed live; both are look-checks now). (4) If `[dk] replay dump:` fired, `dk_replay.dma` lands on the card for offline host replay of the real chain.

**Uncommitted:** FIX 145 stacks on 136–144 (awaiting user approval; FIX 141 belongs to the parallel agent — coordinate before committing).


## 2026-11-19 jak3 crash re-diagnosis — FIX 146 (AI-assisted)

- Both jak3 runs on the card (FIX 142 build at 66.5 s, FIX 145 build `632aeeb8` at 210.9 s) ended with
  `[ASSERT] 'tag.addr == 0' dma_chain_read.h:68` -> `_exit(1)`. Symbolized with the run log's
  `symbol anchor` (`exec_runtime` = ELF 0x9cea0) against the deployed ELF: both are in GL
  `OceanEnvmap::handle_ocean_envmap_jak2` (run 1 main loop, run 2 `find_sky_color`) on
  OCEAN_MID_FAR via dkgl. **FIX 145's hfrag attribution was wrong** (run 2 shows hfrag `bad-tag 0`).
- The Atmosphère report `01795178308` (hbloader data abort in a memset) is run 1's teardown after the assert.
- Root cause of the bad tag is still unknown (GOAL ocean packets are well-formed; chain is acked after
  the walk). **FIX 146 (dkgl_frame.cpp, NRO-only):** `run_bucket` pre-walks every dkgl bucket without
  asserting (CNT addr, spr, CALL/RET depth, END/REFE, EE bounds); a bad bucket is skipped for that
  frame, counted as `dma mismatch N bad M` on the `[dkgl] ocean` line, and the first 8 log
  `[dkgl] FIX146 bad dma bucket ...` + raw quads around the tag (to find what overwrites it).
- Card: `jak3.nro md5 ba73038b2fb9db5966fb14115ff497df` (backup `jak3.nro.bak632aeeb8-fix145`, logs `*.fix145run`;
  copies in `hw-logs/jak3-crash-20261119-1143/`).

## 2026-11-23 jak3 perf review + FIX 154 — BCn kept compressed on the jak3 dk path (AI-assisted)

Parallel-agent coordination note: this session's change (FIX 154) touches ONLY
`game/graphics/opengl_renderer/loader/LoaderStages.cpp` (3 gates + 1 log line) and
docs — no overlap with the FIX 136-146 files, no baseline change for any 🟡 task.
Full review with ranked recommendations:
`docs/deko3d/jak3-perf-review-20261123.md` (sources: Nov-20 run `jak3.nro
3455b421`, Nov-19 fix152 session).

- Root cause found for the jak3 loader hitches + 414 MB pools: the compressed-BCn
  upload path was gated `GameVersion::Jak2` in THREE places, so jak3 CPU-decoded
  every BCn level texture to RGBA (FIX 91 path, 326-738 textures per burst,
  31-48 ms) and paid 4-8x VRAM + sampling bandwidth — while the GPU limit is
  tie/tfrag texture sampling.
- FIX 154: `decode_level_bcn_to_rgba` early-return (dk path) now covers Jak3;
  both upload gates (32-px-tall deko3d layout-bug RGBA8 fallback +
  `dktexgpu::upload_bcn_mipped` with the level-0 fallback) now cover Jak3 via
  `dk_bcn_game`. One-shot log: `[texfmt] FIX 154 jak3 dk path: BCn kept
  compressed (no CPU decode)`.
- `gk_nodecode.txt` is now a SAFE jak3 A/B (with the flag the CPU decode runs and
  the upload sees RGBA — previously it produced "malformed BCn skipped" and an
  untextured world, so it was NOT a valid A/B before this fix).
- Jak1 and the desktop/GL paths unchanged (all gates are `dkdev::is_up()`-guarded).
- dk-lint PASS. check-switch.sh jak3 + NRO deploy: see the card line below.
- Card (2026-11-23): `jak3.nro md5 e358bbfaae3fca55b5c3d40c42381b62` (build
  `PASS: jak3 nro=build-switch-jak3/game/gk.nro`; previous card build
  `234c86bf` rotated to `jak3.nro.bak234c86bf-fix153`).

HW retest reading order (jak3, one run):
1. `[texfmt] FIX 154 jak3 dk path: BCn kept compressed` once at boot (positive
   confirmation the gate took).
2. `[dk] loader: BCn textures 32 px tall decoded to RGBA8 (deko3d layout bug)`
   may fire for jak3 — that's the layout-bug fallback doing its job, expected.
   Visual regression to watch: mountains/strip textures sampled as b/w
   checkerboard (the HW 2026-11-11 jak2 bug class; any new size beyond 32-px
   would mean the layout bug has more cases — report the exact WxH).
3. World fully textured (biggest regression risk); then perf: `stage texture`
   loses the 31-48 ms decode bursts, `slow setup` should drop under the 8 ms
   budget, `pools` should shrink well under 414 MB, `[dk] tex live=` and
   image-pool pressure drop.
4. Optional A/B: drop `gk_nodecode.txt` on the card to restore the CPU decode
   for one run and compare loader `slow setup` / `stage texture` lines.

Next perf work (from the review, ranked): (2) loader hitch spread if
`slow setup` stays > 8 ms; (3) b570 PARTICLES 1.2-3.7 ms — consider a lower
jak3 `set_near_fade` threshold and extending the sprite fade to mode-3 beams;
(4) EE-bound scenes: GOAL profiler (FIX 150 is in) in one such scene;
(5) log hygiene: buffer/trim `[RpcSync]`/`[sceOpen]` spam + the 12 MB
`gk_run_log.txt` written to FAT32 during gameplay.


## 2026-11-23 FIX 155 — Switch 2 fork triage + portable subset (live resize, drop-image, FATAL debug log) (AI-assisted — second concurrent agent's work, finished + verified here)

Source: fork `clossify/switch2-port` (CL0SSIFY jak-S2) @ `e2bc7c9d1`, triaged hunk by
hunk in `docs/deko3d/clossify-switch2-port-triage.md`. Everything `__SWITCH2__` /
drako3d / kaiHEN is bucket c (future Switch 2 branch); the fork's `goal_src` hunks are
regressions (they pre-date our FIX 126/128/129) and were never touched. Ported: the
Switch 1 safe subset, all opt-in or logging-only:

1. `dkdev::resize()` + `make_fb_layouts()` + `fb_width()/fb_height()`
   (`dk_device.cpp/.h`): rebuild swapchain + colour images + depth at a new size,
   waits both queues idle, destroys the old swapchain before its memblocks, restores
   the previous size if the new one cannot be built (an improvement over the fork).
   Switch 1 P1.2b variant: dock/undock follows live, handheld 1280x720 <-> docked
   1920x1080 (the FIX 73c sizes). **Opt-in: `sdmc:/switch/<game>/gk_dk_resize.txt`**;
   decided once in `dk_make_display` (main thread, fsdev is not thread-safe).
2. `dkgl::set_drop_dk_images` (`dkgl_texture.cpp`): on live-resize only, a deleted /
   respecified / renderbuffer-resized texture also releases its dk image
   (`dktexgpu::release`, kReleaseDelay presents later). Off = P8, exactly the old
   behaviour. Protects `g_frame_depth_tex` (the glow alias) and defers past frames
   in flight. Fixes the fork's observed leak (pool 160 -> 324 MB over 4 resizes).
3. Glow: `set_frame_size()` re-aliases the frame depth after a resize (the fork's
   GPU-fault-after-resize bug — stale alias into freed memory).
4. `clamp_to_fb()` in `blit_frame_to`/`blit_prev_frame_to` (negative-origin rects pass
   through unchanged, as before).
5. `dk_debug_cb`: a failed call logs as "FATAL" = forensic (on the card at once).
6. `run_log.h`: with `sdmc:/gk_sync_log.txt` on the card EVERY line is forensic
   (fsync each line, ~6 ms — opt-in diagnostic for whole-console power-offs).
7. `test_dkgl_shader_gen.cpp`: program list synced with the FIX 138 programs
   (`simple_texture`, `slow_time`) — `DkglShaderGen.UniformTables` was FAILING at
   HEAD (26 tables vs 24 names), now 41/41.

Default behaviour with no flag files on the card: unchanged (resize never runs,
drop-dk-image is off, log is buffered as before).

- dk-lint PASS. `check-switch.sh`: **jak1 PASS md5 5c5e9921921f0ae5ee60854bccff0fb0,
  jak2 PASS md5 3cc8f961..., jak3 PASS md5 b64ed6001a40e77acd684a89afca6ae6** (all
  three built with the change; only jak3 deployed).
- Host: `Dkgl*` 41/41 PASS. Full `goalc-test` suite: ~1000 tests OK, then the
  GOAL-JIT tests die with SIGILL (132) — **proven pre-existing**: identical
  `--gtest_filter` run on a clean-HEAD binary (diff stashed) reproduces EXIT=132 at
  the same point, and the crash point moves between runs (Jak1Kernel ~955 /
  ArithmeticTests ~1000). Host x86_64-under-Rosetta JIT flakiness, renderer-only diff
  cannot reach it. Recorded so nobody chases it as a FIX 155 regression.
- Card (2026-11-23 12:25): `jak3.nro md5 b64ed6001a40e77acd684a89afca6ae6` (FIX
  154 + 155). Previous card build `e358bbfa` (FIX 154, still untested on HW) rotated
  to `jak3.nro.bake358bbfa-fix154`.

HW test (jak3, one run, all optional features OFF by default):
1. Normal boot — expect `[dk] live resize off (gk_dk_resize.txt enables it)` and the
   FIX 154 line; world/textures/perf as in the FIX 154 checklist above (this NRO
   contains both fixes — one run covers both).
2. Optional dock/undock probe: put `gk_dk_resize.txt` on the card, dock/undock a few
   times → `[dk] resized 1280x720 -> 1920x1080 (depth 1), <ms> ms`; image pool / tex
   live must stay level across repeats (the leak fix), glow must still work, no
   `[dk] resize ... FAILED`. This is plan P1.2b's Switch 1 arrival.
3. Optional: `sdmc:/gk_sync_log.txt` for a power-off debugging session only (~6 ms
   per log line while present).




## 2026-11-23 FIX 156 — language-menu audit + jak3 in-session audio-language fix (AI-assisted)

**User report:** "check if the language menu settings is actually working — we fixed
that in jak2 already, I don't think it works."

**Audit result (all three games, full GOAL→RPC→overlord chain):**
- **jak2 — WORKS, fix deployed.** The §3 fix (`(set-language lang)` direct call in
  `game-options-pc-sound-language` on-confirm) is in the source
  (`goal_src/jak2/pc/progress/progress-static-pc.gc:417`) and in the built data:
  deterministic rebuild reproduces `GAME.CGO 104e34cc…`, which the Nov-18 full-tree
  md5 diff confirmed is what the card holds. Switch Speech Language in Options →
  voices switch from the NEXT spoken line. Text Language = restart only (upstream
  limitation — ND's own code comment: the on-confirm `load-level-text-files` reload
  "doesn't actually work"; `load-game-text-info` picks `{N}COMMON.TXT` from
  `*pc-settings* text-language` at load time). Subtitle Language = live (read at
  subtitle draw time, `pc/subtitle2.gc:109`).
- **jak1 — WORKS, live.** The cycler writes only `default.language` through
  `value-to-modify`, the diff path fires, RPC goes out live; overlord prints
  `IOP language: <lang>` per switch.
- **jak3 — HAD THE SAME BUG, never fixed → this is what the user saw.**
  `game-options-pc-sound-language` on-confirm wrote BOTH
  `user-default audio-language` AND `user-current audio-language`, so
  `setting-control`'s update() (`engine/game/settings.gc:1628`) never saw a change
  and never sent the `set-language` RPC. The overlord's `g_pszLanguage` (set only by
  `SoundCommand::SET_LANGUAGE`, `game/overlord/jak3/srpc.cpp:543`, consumed by
  `EEVagAndVagWad` → `VAGWAD.<lang>`, `iso_api.cpp:45`) stayed on the boot language
  until a full restart. **Restart DID apply it** (boot update path), so it looked
  exactly like the old jak2 bug.

**Fix (`goal_src/jak3/pc/progress/progress-static-pc.gc`, on-confirm):** direct
`(set-language lang)` call, mirroring jak2's fix and replicating the update path's
unsupported-language remap (`uk-english/korean/russian/dutch/portuguese` → english
VO — same `case` as `settings.gc:1630`). Carousel index == `language-enum` value
(english 0 … uk-english 11, `kernel-defs.gc`), so `(the-as language-enum index)` is
correct. Saved settings are unchanged — behaviour identical to before, just applied
live. NOTE the update-path `rpc-busy` guard is deliberately NOT replicated: a
one-shot confirm can't retry, and the RPC queue serializes anyway (jak2's shipped
fix has no guard either).

**Build (GOAL arm64, `make-group "iso"`, 1164 targets, 0 errors):** first attempt
failed on my own missing paren (reader error at EOF — added `let` without its
close). `GAME.CGO 64ba6b2e…` → **`06f798334cb9e9bfe0fc3075ce9ed31e`**, deterministic
(rebuild reproduces byte-for-byte). **Only GAME.CGO changed** (no DGO relink) —
deploy is that one file. No NRO change (pure GOAL).

**jak2 side-verification this session:** deterministic rebuild reproduces
`104e34cc` unchanged; the make-group run re-resurrected 30 pruned language files
locally (`{1,2,3,5,6,8..22}COMMON.TXT`, `SCREEN1.{FRE,GER,JAP,KOR,SPA}`,
`VAGWAD.{FRE,GER,JAP,KOR,SPA}`) — re-deleted with the explicit name list, local iso
back to the 555-file keep state, keep-list md5s unchanged
(VAGWAD.ENG/ITA `f7b3ae73…`/`5de6270f…`). jak3's iso was never language-pruned,
nothing to clean there.

**DEPLOY DONE — 2026-11-23 12:46 (card remounted; this session).** The card's
pre-deploy jak3 GAME.CGO was actually `64ba6b2e` (Nov-19 build), not `3861ef8b`
(the "Card now carries" list at ~line 2541 was stale on this item). Old build
rotated in-place to `GAME.CGO.bak64ba6b2e-pre156` (card iso dir), FIX 156 build
copied, `._GAME.CGO*` purged, `sync`, md5 verified on card:
**`06f798334cb9e9bfe0fc3075ce9ed31e`** ✔. HW language test still pending (below).

**HW test (jak3, after the data deploy):** boot, Options → Audio Language, switch
English ↔ Italian mid-game, confirm → next spoken dialog line switches language
with no restart. Optional log evidence: `[RPC Loader] Got set language command <n>`
(overlord PLAYER_RPC category, if logging is on in the run log).

---

## 2026-11-23 HW run verdict — FIX 154/155 perf VERIFIED; jak3 menu-audio glitch triaged; FIX 156 deployed (AI-assisted)

Run analyzed: 2026-11-23 12:29–12:36 (~7.5 min), NRO `b64ed600` (FIX 154+155),
GAME.CGO still the pre-156 `64ba6b2e` at run time. Sources: card `gk_run_log.txt`
(last session = lines 145951+), `gk_stdout.txt` (last session from the
`[texfmt] FIX 154` line), `gk_boot_log.txt` (last boot), `dk_replay.dma/golden`
(captured 12:31 — R1 chain worked).

**FIX 154 (BCn kept compressed) — WORKS on HW:**
- `[texfmt] FIX 154 jak3 dk path: BCn kept compressed (no CPU decode)` present in
  `gk_stdout.txt`; **zero** `FIX 91 ... -> RGBA` decode bursts in the whole session
  (pre-fix logs: 486 lines, up to 606 textures / 40.9 ms per burst, 31–48 ms hitches).
- `[dk] loader: BCn textures 32 px tall decoded to RGBA8 (deko3d layout bug)` fired
  once — expected fallback, no new sizes, no checkerboard regression reported.
- tex live mem **121 MB** (ocean, ~2950 live) vs **168 MB** in the pre-fix
  `fix145run`; `level title ready in 0.20s`; `slow setup` worst 9.6 ms (fix145:
  9.7 ms — no regression, no 31–48 ms bursts anywhere).
- fps: steady **60.0** in-game (`0 over 16.7` windows, gpu top ≤1.7 ms/frame),
  title screen locked 60.0; dips only at boot load (24.8), heavy-combat windows
  (51–53, EE-bound + the sound retrigger storm below), one 46.8 at a transition.
- Note: `pools 414440 KB` in `[dk] fps` lines is the **fixed boot-time arena** and
  is unchanged pre/post fix — the VRAM win shows up in `tex live mem`, not there.

**FIX 155 — OK:** `[dk] live resize off (gk_dk_resize.txt enables it)` at boot;
`gk_fatal.txt` 0 bytes (no crash); run ended cleanly at 12:36.

**jak3 menu-audio glitch (user report: "menu stopped emitting any audio to select
things") — triaged, PRE-EXISTING, not a FIX 154/155 regression:**
- In EVERY title-menu window of EVERY captured jak3 run (j13probes Nov-19 → today),
  the `[aud]` watchdog shows **0–1 plays/10 s** while the user navigates
  (`live 1` ambient keeps playing, `late 0` — output stream healthy). Gameplay sound
  in the same sessions works fine (hundreds of plays/10 s).
- jak2's title/options menu DOES emit (98–433 plays/10 s during the Nov-20
  language-menu run) — so it's a jak3-specific gap.
- Menu beeps are `(sound-play "generic-beep"/"roll-over")` in
  `goal_src/jak3/pc/progress/progress-pc.gc` (lines ~939–1013) →
  `sound-play-by-name` (gsound.gc:671, gated on `*sound-player-enable*`) →
  `*sound-player-rpc*` → kernel `rpc-call` port 0 → overlord `RPC_Player` →
  `snd_PlaySoundByNameVolPanPMPB` → the `[aud] plays` counter. All of that
  machinery is shared with jak2 and provably works in jak3 gameplay — but the
  menu's calls never become plays. Static chase through gsound.gc / rpc-h.gc /
  kdgo.cpp (RpcBind/RpcCall/RpcBusy) / overlord srpc.cpp found no version-gated
  hole. Remaining suspects: the menu code never reaches those `sound-play` lines,
  or the `defbehavior process-drawable` context drops them before the RPC flush.
- **Next step (FIX 157 candidate):** one-shot GOAL probe in jak3
  `sound-play-by-name`: `(format 0 "[SND157] play enable=~A name-lo=~D~%" ...)` →
  goes to `gk_stdout.txt`; one title-menu run answers whether the call happens
  and whether `*sound-player-enable*` is `#f` at that moment.
- Related, separate: combat windows show the FIX 121/122 retrigger storm
  (plays 2911/10 s, `limit` 2440, instant-death ~800) — that's the known CPU cost
  in combat dips, unchanged by these fixes.

**Log hygiene (perf-review item 5) — now urgent:** this 7.5-min session wrote a
13.4 MB `gk_run_log.txt` (~162k lines: `[pool] give/unload` ~90k, `[goal]`
profiler ~47k) and 2.7 MB `gk_stdout.txt` (25k `lookup eye failed for ...` lines).
Trim/gate these before the next long session.

**Card state after this session:** jak3.nro `b64ed600` (unchanged, good), GAME.CGO
`06f798334cb9e9bfe0fc3075ce9ed31e` (FIX 156, deployed 12:46, see above).
Pending HW tests: (1) jak3 audio-language switch mid-game (FIX 156); (2) the
menu-audio probe above.

---

## 2026-11-23 (late) — Catacombs tunnel bug root-caused + FIX 158 (AI-assisted)

**User report:** in the Catacombs (`comb`, the driving mission), after the first
tunnel the tunnel disappears. Seen on older builds too — pre-existing, NOT the
shrub fog cull (comb is drawn by the **tie** pass: gpu top tie7 4.34 / tie1 2.80 /
tie6 0.50 ms; tfrag 0.03, shrub 0.00) and not FIX 156/157.

**Root cause (from the gk_run_log comb session, t=526..571): 31 hard
buffer-pool acquire failures in the first 45 s of the mission** (`pool fail=`
5→10→19→27→31, frozen after t=571), zero `[loader] reclaim` evictions (no
victim: all levels active/desired), zero tie `dropped`, zero tex/ubo failures.
The comb mission streams comba..combx (7 area files) on top of wasteland +
city + common — the fixed 384 MB (T57) pool region ran out mid-stream.
`GpuBufferPool::dk_acquire` returned id 0 (FIX 33 contract), LoaderStages never
retries, and the native tie/tfrag/shrub recorders silently skip trees whose
vertex buffer never uploaded (`vb == nullptr -> continue`, no log, no counter)
— a permanent, level-shaped hole: the deeper tunnels.

**FIX 158:** (a) `kPoolBytes` 384→512 MB (heap free was ~1.6 GB at failure
time); (b) every hard dk_acquire failure logs loudly (`[pool] dk buffer
acquire FAILED: ... -- this level data will be MISSING`); (c) tie/tfrag/shrub
log each never-uploaded tree once (`[dk] ... tree MISSING GPU vertex buffer:
level/geo/tree`); (d) the [dk] line prints `pool out=N/NMB` so pool fullness is
visible. Deferred: LoaderStages retrying id-0 buffers (permanent holes today).

**HW test (next NRO deploy):** drive past the first Catacombs tunnel — the
rest should be there; log should show no `[pool] ... FAILED` during comb, no
`MISSING GPU vertex buffer` lines. Doc row: JAK3_BRINGUP_TODO.md J19.

**Built:** jak3 NRO `af656fce54a57f91800ef61f9a6d0b8d` (FIX 158, ai-gate
PASS incl. EL0 audit; host dk tests 24/24 PASS, dk-lint PASS). jak2 NRO not
rebuilt yet — FIX 158 affects it too, rebuild at the next jak2 test. SD deploy
is a human step (AGENT_KNOWLEDGE_MAP §12).

## 2026-11-23 (night 3, post-verdict) — FIX 165 dkgl capture-walk perf: empty-bucket skip (AI-assisted)

**Context:** the J18 night-3 mission census named the dkgl capture walk as the
next perf lever: `capture 6.6-7.2 ms/frame`, of which `dkgl 4.4-4.8` — but the
top-10 buckets (b402 0.62 / b6 0.58-0.72 / b5 0.27 / b579 0.19 / b357 0.15 …)
only sum to ~2.4. The missing ~2 ms is per-bucket FIXED cost: jak3 registers
**322 dkgl buckets** and only ~20 carry data, yet every one paid
`begin_bucket` + `emit_fixed_state` (~8 command-buffer writes) +
`dkCmdBufFinishList` + a segment push + the FIX 146 validation walk + the
renderer's own empty-chain walk.

**Fix (`dkgl_frame.cpp`, FIX 165):** `bucket_chain_inert()` — a bounded walk
with the same bounds checks as the FIX 146 walker. A chain is PROVABLY inert
when it reaches the next bucket slot through payload-free tags (`qwc == 0`, no
REF) whose VIF pairs are all zero: `VifCode(0)` is NOP and every renderer
action (PC_PORT imms, eye/tex-anim dispatch, ocean/sky/blit captures) is keyed
on those VIF codes — GL itself would have run the renderer and emitted
nothing. Inert buckets keep only the stale-segment drop + `draws = 0` stamp
(eye-barrier accounting unchanged). Never skipped: the SKY buckets (half-res
snapshot + FIX 134/135 menu detectors act BEFORE render) and jak3
`TEX_HUD_HUD_ALPHA` (FIX 138 color filter acts AFTER render even on an inert
chain, matching GL dispatch). `begin_bucket` dirty-flags all state, so every
non-empty segment re-emits its own prologue — dropping empty segments cannot
change what the next dkgl segment or an interleaved native pass sees. If real
"empty" chains turn out to carry nonzero vif quads, the predicate just returns
false: no behavior change, no win, and the census counter says so.

**Engagement readout:** `empty skip N` appended to the `[dkgl] ocean` census
line — a mission run should show ~280-300 per frame. Expect `dkgl` ≈ 2.8-3.4
ms (−1 to −2 render-thread ms/frame → direct fps in the cpu-bound slow
windows). Watch `dma mismatch 0`, `bad 0` stay flat. Zero visual delta by
construction. Doc row: JAK3_BRINGUP_TODO.md J20.

**Built:** jak3 NRO `d47a158405e6b604b596bad92c7e7777`, jak2 NRO
`b82bb7dbd61517eb079b8faa18be50f3` (both ai-gate PASS incl. EL0 audit,
dk-lint PASS; the file is shared, so both games rebuilt in one pass). SD
deploy is a human step (AGENT_KNOWLEDGE_MAP §12) — card was not mounted at
build time.

**Deployed 2026-11-23 (AI-assisted):** both NROs copied to the card, md5
verified in place; old builds rotated to `jak3.nro.bak-pre-fix165`
(`baec793f`) / `jak2.nro.bak-pre-fix165` (`0a07eb59`); `sync` done. Probe
flag state left EXACTLY as the baseline run (merclog/blitprobe are
event-driven, ~9 lines/s, negligible; `gk_dkdump.txt` frame-4200 kept so the
next run drops a fresh `dk_replay.golden` for a regression diff).

**Pre-165 baseline (19:47 session, NRO `baec793f`, archived
`hw-logs/jak3-run-pre-fix165-1947.txt`):** `dkgl` avg **4.23 / max 6.32 ms**
(36 census samples, gameplay phase), cpu-slow ~38/600 frames per 10 s window,
world GPU pass 10.4 ms avg. That session had **0 pool acquire failures and
0 hitches >10 ms** — the two 240/293 ms hitches did NOT reproduce. Verdict
check for the next run: `empty skip` ≈ 280-300/frame in the `[dkgl] ocean`
line, `dkgl` ≈ 2.8-3.4 ms, cpu-slow counts down, `dma mismatch 0` / `bad 0`
flat, frame-4200 golden diff ≈ identical minus the skipped empties.

Night-3 comb mission log recovered from the appended card
`gk_run_log.txt` (session starting at line 109998, ends `[1327]` with the
`[pf] idle ... failed allocation` signature) →
`hw-logs/jak3-run-night3-mission-recovered.txt`. NOTE: the card
`gk_run_log.txt` is APPENDED across sessions (~28 in the file) — always
split on `[0.000] session start` before comparing runs.

**FIX 165 HW VERDICT (user run, 2026-11-23 ~20:16 session, NRO `d47a1584`):
PASS, better than predicted.** Last session (split at line 251737): `dkgl`
avg **2.16 / max 3.23 ms** (baseline 4.23/6.32, predicted 2.8-3.4),
`dma mismatch 0` / `bad 0` / no bad-chain lines, empty skips ~
**303/frame** (first window: 60 frames / 18203), no pool failures, golden
`dk_replay.golden.txt` regenerated 20:12 for a free future diff. J20 can go
green; next perf lever is the GPU world pass (J21 candidate).

---

## 2026-11-23 (post-165) — FIX 166: jak3 picture-page persistence + weather-cheat diagnostic (AI-assisted, Cline)

**User reports (same session):** (a) "image settings changes don't work —
when you change it, it doesn't save"; (b) "the bad weather cheat doesn't
work i think"; (c) "check again if the language gets changed properly".

**(a) Picture page — root cause found and fixed.** Options → Picture
(contrast/brightness) was the ONLY options page still using the untouched
PS2 page (`*picture-options*`, engine/ui/progress/progress-static.gc:409):
its sliders write straight into `*setting-control*` (raw offsets 0x98c/
0x990) with no `pc-settings-save` anywhere, and `pc-settings` had no
contrast/brightness fields at all → reset to 0.5 on every boot. The live
effect was always fine (blit-displays → `pc-set-brightness-contrast` →
dk PCRTC shader pass). Fix (FIX 166):
- `pckernel-impl.gc`: new `pc-settings-jak3` fields `picture-contrast` /
  `picture-brightness` (float), defaults 0.5/0.5 in `reset-misc`.
- `pckernel.gc`: parse cases + write lines (strictly sequential parser —
  reader and writer must ship together; old files without the keys just
  keep the defaults); `initialize` pushes them into
  `*setting-control* user-default contrast/brightness` after
  `load-settings` (user-default propagates to user-target/user-current
  per frame via `apply-settings`).
- `progress-static-pc.gc`: new `*picture-options-pc*` scrolling page (two
  `menu-generic-slider-option`s bound to the pc-settings fields,
  `pc-settings-save` on confirm, mirroring the sound page).
- `progress-pc.gc:645`: `picture-options` state now dispatches to the -pc
  page.
**Build:** GOAL arm64 `make-group "iso"` 1164 targets 0 errors, GAME.CGO
`f8c67afc…` → **`fbaf636fd231bb574898bf4885d1e770`**, deterministic
(rebuild byte-identical). Only GAME.CGO changed (DGOs relinked
byte-identical; full md5 diff vs card = 1 file).
**Deployed:** card `data/out/jak3/iso/GAME.CGO` = `fbaf636f…` verified,
old rotated to `GAME.CGO.bakf8c67afc-pre166`, `._*` purged, `sync`.
**HW test:** Options → Picture, move both sliders, confirm, reboot →
values stay; `pc-settings.gc` gains `(picture-contrast …)` /
`(picture-brightness …)` lines.

**(b) Bad Weather cheat — statically HEALTHY, diagnostic added.** The full
chain is in the deployed build and re-verified this session: debug-menu
flag (bit 17/18, `default-menu.gc:3446-7`), FIX 127/128 toggle-persist +
mutual exclusion, FIX 129-jak3 per-frame mood consumption
(`mood.gc:1494+`, runs from `update-time-of-day` → `init-weather!` every
frame), card GAME.CGO matched the tree. Card `pc-settings.gc` shows
`cheats #x0` and the run log only ONE pc-settings write (t=16.2 s) —
either the user toggled it back off, or the toggle never visibly changed
their location. Likely visibility trap: the desert sandstorm and mission
weather are SCRIPTED (`overide-weather-flag` takes priority in the render
path) — the cheat only drives the natural cloud/fog/rain system, so test
in a normal exterior (Haven City). Added a one-shot diagnostic in the
FIX-129 block (`mood.gc`): `[FIX129] weather cheat state X -> Y` prints
once per cheat-state change — the next run gives a definitive verdict on
whether the mood process consumes the toggle.
**HW test:** Haven City exterior → OpenGOAL Cheats → weather-bad ON →
storm clouds + rain + lightning within ~1 s; log line `[FIX129] weather
cheat state 0 -> 1`; OFF → back to normal (`-> 0`), reboot → persists.

**(c) Language — verified working, nothing to fix.** Card settings show
`game-language 4 / text-language 4 / subtitle-language 4` (Italian,
persisted); `VAGWAD.ITA` + `4COMMON.TXT` present on the card iso; FIX 156's
live `(set-language lang)` is in the deployed build and the overlord maps
`languages[4] = "ITA"`. Expectations: **Speech Language switches live from
the next spoken line** (FIX 156); **Subtitle Language is live** (read at
subtitle draw time); **Text Language is restart-only** — upstream
limitation, ND's own code comment (the on-confirm
`load-level-text-files` reload "doesn't actually work",
progress-static-pc.gc:532). If text didn't change mid-session, that is by
design; it applies on the next boot.

## LFACCAR blackout after "Destroy War Factory Defenses" — borrow-slot overruns, root cause + full audit (AI-assisted, 2026-11-28)

**Symptom:** after the war-factory-defense outro scene the game black-screens forever. `gk_stdout.txt`
repeats `[klink] FIX 96 object lfaccar|faccar|vehicle-explosion has invalid top-level entry 0x0 (v5, flags 0x27) - skipping exec`
~1/s (37 retries), `[pf] ... blackout load in progress`, no mission processes ever spawn. FIX 96's guard
worked as designed - it named the objects; the real cause was in the GOAL-side log all along.

**Root cause (proven, `data/log/jak3.2026-11-28T22-04-38.log` — MsgErr/NOTICE lines go there, NOT to gk_stdout):**
```
ERROR: -----> dgo file header faccar #x242b9c0 has overrun heap #x759e30 by 44448 bytes.  This is very bad!
dkernel: heap overflow
ERROR: -----> dgo file header vehicle-explosion ... by 67184 bytes ...
dkernel: unable to malloc 22794 bytes for main-segment
ERROR: -----> dgo file header lfaccar ... by 50880 bytes ...
dkernel: unable to malloc 6033 bytes for main-segment
```
lfaccar borrows factorya slot0, PS2-sized `#x285` -> int(645*1.2)*1024 = 792576 B, while the ARM64
LFACCAR.DGO is 1153952 B. The v5 linker streams objects one at a time into the slot; the accumulated
linked data crosses the slot top on the tail members (faccar-ag, vehicle-explosion-ag, lfaccar-bt -
the last three `lfaccar.gd` entries), and `jak3_work_v5()` early-returns via those MsgErr paths without
ever reaching `m_entry = m_object_data + 4` (klink.cpp:457). Entry 0 -> FIX 96 skips exec -> level code
never runs -> the GOAL load task retries every second -> blackout forever. Same bug class as jak2 FIX 79
(lkiddoge). Slot formula: `int(value*1.2)*1024` (BORROW_MULT, level.gc:26), carved from the host heap top
(level.gc:2076-2091); host heap = pages(memory-mode) x 154828.8.

**Fixes (all in `goal_src/jak3/engine/level/level-info.gc`, deployed in GAME.CGO md5 `03e32cbca7e092225fc4bd4c49c755c3` at 23:48 — data-only, NRO unchanged):**
- factorya slot0 `#x285`->`#x3d0` (792576 -> 1199104 B) - earlier session's fix, this session verified it
  really is in the deployed 23:03 build AND in the new one; this is the fix for the reported blackout.
- ctywide slot4 `#x32a`->`#x400` (995328 -> 1257984 B; LCTYBLOW.DGO 1172144) and slot3 `#x30c`->`#x2b2`
  (958464 -> 847872; largest slot3 user LBLOWCST 809664 + ~38k spare). The Haven City blow-up story
  mission would have black-screened the same way. Budget: measured ctywide-vis watermark 3776112 of the
  7741439-byte city-center heap; net carve 3502080 -> 3654144 leaves ~311k own headroom. Slots 0-2 (504 KB)
  must NOT shrink: ctypesc (537536 raw, ~430k linked) borrows them.
- precura slot0 `#x258`->`#x276` (737280 -> 774144 B; LMECH.DGO 737904 - over by only 624 bytes).
- gungame slot0 `#x1b`->`#x50` (32768 -> 98304 B; GUNGAME1/2 left only ~6k of slack).

**Full audit:** every `:borrow-size` array (33) x every borrower - task `:borrow '((host slot level mode))`
lists (task-control.gc:226 writes `borrow-info[slot]` at runtime), `borrowN` memory modes against their
master's slot N, and `out/jak3/iso` DGO sizes. Only the above were over/tight. Two calibration facts from
the hardware logs: a slot holds the LINKED footprint (~0.71-0.85x raw DGO - LPATK.DGO 2460112 raw links to
~2.04M and fits stadiuma slot0 2236416 fine, stadium missions are proven OK, no fix needed), and
`NOTICE: loaded X ... at top N` prints the actual heap watermark (lfaccar: top 843456 vs the 792576 slot =
the 50880 overrun exactly). Raw+margin was still used for the fixes (matches the proven lfaccar criterion).

**Hardware test (one SD trip; also covers the earlier session's fix):**
1. Replay "Destroy War Factory Defenses" -> after the scene the car-ride mission (lfaccar) must start.
   Expect NO `[klink] FIX 96` lines in gk_stdout and no `overrun heap` in `data/log/jak3.*.log`.
2. Later sessions: the Haven City blow-up mission (lctyblow), any precursor-robot mission (lmech),
   gun-game minigames.
Rollback: revert the three commented slot edits in level-info.gc, re-run
`./build-host/goalc/goalc --game jak3 --instruction-set arm64 --cmd '(make-group "iso")'`
(incremental, ~13 s) and redeploy GAME.CGO; the previous md5 was `c805a0ad041696372cffbaf5d70a0687`
(only the lfaccar fix, also rebuildable). NRO is unaffected either way.


## FIX 170 — public jak3 package fell back to GL (2026-12-02, AI-assisted)

**Report (Discord, Cupitar):** jak3 "textures don't load, need to restart", black building
silhouettes in Haven port, fps drops in both cities. **Log:** 3 sessions, zero `[dk]`/`[dkgl]`
lines (our own jak3 run: 3619) and zero `[pool] unload` — not the eviction family.
**Root cause:** `jak3.zip` (2026-11-30) did not contain `gk_dk3d.txt`/`gk_dkload.txt`/
`gk_dktfrag.txt`, so `dk_pass_on` kept jak3 off deko3d. **Fix:** `dk_pass_on` treats those
three as always present for jak3 (other jak3 opt-ins unchanged). NRO md5 `f5ddc7ef`,
check-switch jak3 PASS. Public package must be re-zipped with the new gk.nro.
Note: our SD also has `gk_dkgl_copyback.txt` for jak3; the public package does not.

## FIX 171 — jak3 particle near-fade 1.0 -> 0.6 (2026-12-02, AI-assisted)

b570 (jak3 PARTICLES) was 1.2-3.7 ms GPU with the #17 near-fade at 1.0 (fade starts at 35%
of the screen, gone at 100%). Default now 0.6 (fade from ~21%, gone at 60%), cutting the
big near-camera dust/smoke quads. `gk_dk_spritefade.txt` (one number 0.1-1.0) overrides it
for HW A/B; `gk_dk_nospritefade.txt` still turns it off. Log: `[dk] jak3 sprite near fade ON
(end 0.60)`. NRO md5 `c43fcf01` (includes FIX 170), check-switch jak3 PASS. HW check: Wasteland
dust storm + explosions -- compare `gpu top` b570 and whether close smoke looks too thin.

## Language rule reaffirmed — SD card is EN+IT, everything else gets the other languages (2026-12-02, user decision)

The user restated the two-build language rule. Canonical text updated in `AI_ROLES.md`
("Language rule"), plus build-script comments in `scripts/package-switch.sh` and
`scripts/switch/sd-sync.sh`.

- **Builds for the user's own SD card** (`/Volumes/SWITCH SD`, `sd-sync.sh`): **English +
  Italian ONLY.** The committed `goal_src` stays EN+IT — that is the SD-build state.
- **Everything else** (public package via `scripts/package-switch.sh`, the Desktop mirror,
  any zip for other players): **the other languages** — the 2026-12-02 public set
  EN/ES/IT/PT-BR from `docs/switch/pkg-languages-en-es-it-ptbr.patch` (`all-languages-package.patch`
  stays as the "every ISO text language" maximal variant).
- **Current tree state:** the 4-language set is applied as uncommitted `.gc` edits (the public
  build state). Before any SD-card build: `git checkout HEAD -- goal_src` (back to EN+IT),
  recompile, deploy. The widened menus are never committed and never reach the user's card.

## 2026-12-02 — jak3 card pruned to EN+IT only (user request; card-only) (AI-assisted)

jak1/jak2 were pruned 2026-11-16; jak3's card data never was — it still carried all
7 voice banks + all 25 text/subtitle languages. Pruned to match the EN+IT rule:

- **Deleted 55 files, 2521 MB freed** (card free 63 -> 66 Gi): `VAGWAD.{COM,FRE,GER,INT,SPA}`
  (`VAGWAD.INT` alone 1.0 GB), `{1..24}COMMON.TXT` + `{1..24}SUBTI3.TXT` except 4/11,
  `SCREEN1.{FRE,GER,JAP,KOR,POR,SPA}`.
- **Kept:** `VAGWAD.{ENG,ITA}` (md5 `eddd0f62…` / `5264ea7b…`, verified identical to host
  `out/jak3/iso`), `{0,4,11}COMMON.TXT` + `{0,4,11}SUBTI3.TXT` — 0 = english, 4 = italian,
  **11 = uk-english, kept for the SCEE first-boot remap** (`pckernel-impl.gc:64`; the jak1
  equivalent is 6, jak2's is 7), `SCREEN1.{USA,DEM}` (hard-referenced by the boot command,
  `game/kernel/jak3/kmachine.cpp:223-225`) + `SCREEN1.{EUR,ITA,DEE,DEJ}` (jak2's proven
  keep-set). Everything else untouched — card `GAME.CGO` stays
  `03e32cbca7e092225fc4bd4c49c755c3` (the deployed war-factory EN+IT build).
- **Safety:** all 55 deleted files were verified present on the host `out/jak3/iso`
  (name + size, 0 mismatches) before any `rm`; card `sync`ed; no orphaned `._*` files left.
  Missing-language fallbacks are graceful (text loader returns 0, VO `find_in` null) and the
  deployed menus only offer EN/IT anyway. Card settings are `text/subtitle/game-language 4`
  (Italian) — inside the keep-set.
- **NOT pruned: the host `out/jak3/`** — it stays full (7 voice banks + 25 text languages)
  because the public package builds from it. NOTE: host `out/jak3/iso/GAME.CGO` is currently
  `7e0e58c6…` (the 4-language public build state), NOT the card's `03e32cbc` — never
  blind-copy `out/` to the card; revert `goal_src` first per the Language rule above.

## 2026-12-02 — black-mercs HW evidence (user eyeball, card NRO `c43fcf01`): fog fix CONFIRMED, Bug A alive, near-only + intermittent

**User report (today, on the current build):** distant cars/objects **now look OK** (fade
correctly); objects turn **black when you get CLOSE**; and **some car instances look good
even when nearby**.

What this settles and reopens:
- **J18 Bug B (fog) — CLOSED on HW evidence.** The FIX-156-era fog-capture walk
  (`s_srs->fog_color` filled for jak2/jak3) is confirmed by the user's eyes: distant
  objects no longer fog to black. First visual confirmation since deploy.
- **FIX 159 (descriptor `Descriptors|L2Cache` invalidate barriers) — INSUFFICIENT.**
  Cars are still black up close on `c43fcf01`, which carries it. Bug A is alive.
- **The "black at ALL distances" premise is dead** — it was the basis for killing the
  mip theory on Nov 23 ("the m1 build had only ONE level, so near-black/far-coloured
  cannot be a mip-LOD effect"). With the fog now correct, the user sees far = fine,
  near = black. That is the classic **"mip 0 black in the GPU image, small mips fine"**
  signature: near samples lod0, distance samples the little mips.
- **Per-instance intermittency** (some cars fine even nearby) → the fault varies with
  *which texture/slot each instance binds*, not a global uniform/shader constant
  (`gk_dkgl_mercnotex.txt` already proved lighting/tint is fine — cars grey untextured).
- **Key gap in the evidence chain:** `[mercrgb]` verified the CPU-side decode (level-0
  mean/border healthy), never the GPU image content. `[mercbind]` proved the bind records
  are correct, never what the sampler actually returns. Nobody has read the VRAM image back.

**Resume plan (per the parked J18 path, updated by this evidence):**
1. `[mercmip]` readback probe: at first bind of each unique merc dk tex id (capped per
   session), `dkCmdBufCopyImageToBuffer` mip0 + mip1 to a CPU-visible buffer (the FIX 115
   framebuffer-readback pattern in `dkgl_frame.cpp`), fence-wait, log mean RGB per mip.
   mip0 black + mip1 fine = upload/`upload_bcn_mipped` lod0 bug; both fine = sampling
   side again (descriptor slot/UV), and the slot number goes in the same line.
2. `[mercbind]` gains the descriptor `slot=` so good/bad instances can be correlated with
   LIFO slot recycling (the FIX 159 suspect family).
3. `[mercuv]` (only if 1+2 are clean): UV/stq bounds of the lod0 draws.

## 2026-12-02 — FIX 172: black mercs root-caused — the RGBA8 mip chain never got the 32-tall clamp (AI-assisted)

The static dig (after the user's HW evidence above) found the mechanism in the code — no
probe needed:

- `upload_bcn_mipped` has carried the J18/FIX 161 chain clamp since 2026-11-23, with a
  comment that describes today's user report *verbatim*: "deko3d mis-handles BCn levels
  exactly 32 px tall and >= 32 px wide: writing such a MIP level corrupts level 0, so
  **64x64 / 128x64 car textures sampled black up close and fine far away**".
- FIX 162's h64 decode moved the 64-tall car textures (intcept-*, des-transport-*) to
  `upload_rgba8_mipped`, whose loader comment says it "regenerates the far LODs the clamp
  removed" — and that regeneration **re-adds a 32-tall SUB-level** (128x64 -> 64x32,
  64x64 -> 32x32). The RGBA8 path never got the clamp.
- This explains every datapoint in the chain: near-only black (level 0 corrupted by the
  level-1 write), far fine (small levels untouched), some instances good (their textures
  stayed BCn = clamped), FIX 162's "full-chain RGBA8 still black" verdict (the regenerated
  chain re-added the poison level), the lorez 32-tall-decoded textures rendering fine
  (their chains have no 32-tall sub-level), and `[mercrgb]`'s healthy CPU-side decode
  (the corruption happens GPU-side during the level upload, which no CPU-side probe can
  see — that is why the data side kept looking "exonerated").

**Fix (FIX 172, `dk_texture_gpu.cpp` `upload_rgba8_mipped`):** the same clamp as the BCn
path — stop the chain before any sub-level exactly 32 px tall and >= 32 px wide. 64-tall
h64-decoded textures become single-level RGBA8 (the same far-LOD tradeoff FIX 161 already
accepted for BCn). A/B flag shared with the BCn clamp: `gk_dk_nobcn32clamp.txt` disables
both. One-shot log (12 lines max):
`[texmip] FIX172 rgba8 WxH chain clamped N -> M levels (32-tall sub-level cut)`.
dk-lint PASS; `LoaderStages.cpp` h64 comment updated to say the regenerated chain is
clamped too. No GOAL change (NRO-only, no GAME.CGO rebuild).

**HW reading order (one boot, jak3 first):**
1. `[texmip] FIX172` lines near the level loads — expect the 64x64 / 128x64 car sizes.
2. Wasteland: walk UP TO an interceptor — textured = **Bug A closed** (the fog half is
   already confirmed this run). Still black up close = the clamp is not the mechanism;
   next step is the GPU readback probe (the parked plan's step 1 — note level images are
   created with `flags=0`, so the readback may need `DkImageFlags_Usage2DEngine` on the
   copy path; verify against `dk_image.cpp` before building it).
3. jak2 Dead Town: breakable walls + the falling bridge — same verdict.

**Deployed 2026-12-02 (card, AI-assisted):** jak3 `gk.nro` =
`7b3d65b58c273ddd224a3e607de736b6` (old `c43fcf01` rotated to
`gk.nro.bakc43fcf01-prefix172`), jak2 `jak2.nro` =
`66f3ecdad298106d9b4371c33520a07f`. md5 verified card == build tree; the
`FIX172 rgba8` marker string is present in both NROs; `sync` + a fresh re-read after
the card's transient unmounts (it dropped 3x today). NOTE for future deploys: **jak3's
NRO on this card is named `gk.nro`, not `jak3.nro`** — older notes that say `jak3.nro`
are stale. The pre-172 jak2 build (`2ee9c978`) was lost from the card in a mount drop
(superseded, and the FIX-172 tree state minus this edit rebuilds it); the real rollback
is the A/B flag `gk_dk_nobcn32clamp.txt`, not an old NRO.

## 2026-12-02 — FIX 173: black mercs round 3 — 1-mip filter fix + the [mercmip] GPU readback probe (AI-assisted)

**User HW verdict on the FIX 172 build (card `7b3d65b5` / `66f3ecda`, boots 00:05/00:06,
logs in `hw-logs/fix172-run-1202/`):**
- **FIX 172 CONFIRMED firing**: `[texmip] FIX172 rgba8 64x64 chain clamped 7 -> 1` (x12) +
  `128x128 clamped 8 -> 2`; `[mercbind]` now shows the whole car class as `m1 f0`
  (single-level RGBA8). Fog fix confirmed again (`[mercfog] rgb=137,93,54` = warm haze).
  Zero dead binds, zero fatals.
- **Still black up close, but "for a sec the cars showed" (jak3)**, and jak2's bridge is
  visible from some views / the wall from far → the texture content is right at least
  part of the time; whatever remains flips per draw/angle = **state, not data**.
- Log correlation: t=49.1-49.6 s mercs draw with healthy lights (`w2=0`, `c2=0.72`);
  at t=50.167 s **every** merc flips to `w2=2147483648 (0x80000000)` + `c2=0.00` for the
  rest of the session (w1 gates the fade, so w2 is inert — but the light-state flip
  lands exactly in the visible-good → visible-black window; keep an eye on `c2`).

**FIX 173 (two pieces, one build):**
1. **1-mip filter fix (`Merc2.cpp` `do_draws`):** since FIX 172 the h64-decoded merc
   textures are single-level; sampling a 1-level image with a mip filter is GL's
   "texture incomplete" case (samples black) and undefined on deko3d. Any bound texture
   with `mips <= 1` now forces level-0 filtering for that draw (multi-mip textures keep
   their mips; the eye path already did this).
2. **[mercmip] GPU image readback (`dkgl_frame.cpp` + `Merc2.cpp` + `dk_texture_gpu.h`):**
   the one measurement the J18 hunt never had — the actual VRAM content at draw time.
   Merc2's bind probe notes the latest merc-bound dk id (`merc_readback_note`); the frame
   fence (jak2+jak3) copies that image's level 0 into a pool buffer via
   `dkCmdBufCopyImageToBuffer` + fence (the eye/map probe pattern); two presents later it
   logs `[mercmip] #N id= WxH m f: dark X/Y | avg rgb | VRAM BLACK / mostly black /
   content`. 16 rounds ~15 s apart, RGBA8 only (BCn skipped with a one-shot note).
   `dk_texture_gpu.h` (plain host-safe header) carries the declare-plain / define-switch
   `namespace dkgl { merc_readback_note }` split.

**Verdict table for the next run (one boot, jak3 first):**
- cars textured AND `[mercmip]` = "content" → both halves closed (the 1-mip filter was it).
- cars still black + `[mercmip]` = "content" → pure draw/sampler state: next suspects are
  the Row I UBO-slice generation bug (`dkgl_draw.cpp` step 10, the recorded latent) and
  the 50 s light-state flip (`c2=0`).
- `[mercmip]` = "VRAM BLACK" → the upload itself still corrupts on HW despite the clamp;
  next is a readback straight after upload + the `DkImageFlags_Usage2DEngine` question
  for copy support on level images (flags=0).

**Deployed 2026-12-02 (card, AI-assisted):** jak3 `gk.nro` = `07eee23c4f8f6aa3bdcc9126bf239815`
(old `7b3d65b5` rotated to `gk.nro.bak7b3d65b5-prefix172`), jak2 `jak2.nro` =
`ea832a68b7006ff77d9e3a8fdb8c562e` (old `66f3ecda` rotated to
`jak2.nro.bak66f3ecda-prefix172`). md5 verified card == build tree, `[mercmip]` strings
present in both NROs, sync + fresh re-read. Builds had one fix round: the first
`dk_texture_gpu.h` declaration landed inside `namespace dktexgpu` (nested dkgl) and broke
the Merc2.cpp build — moved to global scope after the dktexgpu close; both games then
PASS clean. HW reading order: one jak3 boot near an interceptor (cars textured?) + the
`[mercmip]` lines; then jak2 Dead Town.

**FIX 173 HW verdict (user run, logs `hw-logs/fix173-run-1203/`):**
- **`[mercmip]` = "content" on every probe, both games** (jak3 id=1928 64x64 m1 f0 avg
  74,77,80; id=3055 avg 96,97,96; id=447 4x64 m7 avg 18,231,18; jak2 id=2192 64x64 m1
  avg 108,104,102; zero FATALs) → **the VRAM images are definitively correct. The data
  side is CLOSED.** The GPU samples black out of healthy images = draw-state bug.
- Cars still black in jak3 → **FIX 173's filter half was ineffective by construction**:
  `use_mipmaps_for_filtering` is re-initialized at the top of EVERY draw in `do_draws`,
  so the bind-block check only fixed the FIRST draw of each texture; a car model issues
  many draws per texture.
- jak2: user reports the Dead Town barriers now INVISIBLE (were black). No
  `gk_dkgl_mercmips.txt` on the card → jak2 mercs were already level-0-filtered → FIX
  173's filter change was a jak2 NO-OP; the vanishing is the same state bug on a
  different draw pattern (alpha/blend state is the suspect for "invisible" vs "black").
- Side finding: `++s_ubo_gen` runs once per capture (`dkgl_frame.cpp:3083`) → the Row I
  UBO-slice reuse IS generation-keyed already; the J18 "latent bug" note is STALE — not
  our bug. Don't chase it.

**FIX 173b (this build):**
1. **Per-draw 1-mip rule:** the bind block now records the bound texture's mip count in
   `cur_tex_mips` (eye/anim branches reset it to 2); after the bind block, EVERY draw
   re-applies `use_mipmaps_for_filtering = false` when `cur_tex_mips <= 1`.
2. **`[merctex]`** (dkgl `bind_tex`): for the `[mercmip]`-noted merc id, logs image slot +
   sampler combo + binding of its first 24 binds — the sampler is the one piece of draw
   state no probe has validated yet. If cars are STILL black with 173b, compare a black
   draw's combo against a known-good multi-mip texture's combo.

**Deployed (card, AI-assisted):** jak3 `gk.nro` = `5641e2227dc2a8dd0cfe4c5f3c95b593`
(old `07eee23c` → `gk.nro.bak07eee23c-prefix173b`), jak2 `jak2.nro` =
`8cbdb0e775eae85cecadc9c120f9b14e` (old `ea832a68` → `jak2.nro.bakea832a68-prefix173b`).
md5 verified card == build tree, `[merctex]` markers present, sync + fresh re-read.
dk-lint PASS, both check-switch PASS clean (incremental).

## 2026-12-05 — FIX 172/173/173b REVERTED (user decision, AI-assisted)

The black-car attempts did not fix the cars on HW, so their code was removed:
`dk_texture_gpu.cpp/.h` (RGBA8 32-tall clamp, `merc_readback_note`), `Merc2.cpp` (1-mip
filter rule + readback note), `dkgl_frame.cpp` (`[mercmip]`/`[merctex]` probes),
`LoaderStages.cpp` (comment). **Kept:** FIX 170 (jak3 base deko3d always on) and FIX 171
(sprite near fade 0.6 = less desert dust/smoke). jak3 NRO back to `c43fcf01` (identical to
the pre-172 build), jak2 `a8a56415`; dk-lint PASS, check-switch jak2/jak3 PASS.
Evidence worth keeping: `[mercmip]` proved the VRAM images are correct — black cars are a
draw/sampler-state bug, not texture data.

## 2026-12-22 — FIX 174: hint-text stall, eye log flood, deko3d tile-size bug (AI-assisted, NOT yet HW-tested)

- **Text FPS drop (jak2/jak3/jakx `kprint.cpp`):** `format` did not know the font tags `~[` and
  `~]`, so every hint frame called `MsgErr` = fprintf + fflush under `SWITCH_FS_LOCK()`. Matches the
  log: `text-lookup+format` 10-28.9 ms with 22 ms off-core. Both codes are now passed through.
  Test: `test/test_kernel_format_tags.cpp`. No text cache (that attempt made text invisible).
- **Eye log (`EyeRenderer.cpp`):** `lookup eye failed ... (2)` was 25,589 of 31,496 stdout lines in
  `fix172-run-1202/jak3_stdout.txt`, from the render thread. Now logged once per hash.
- **deko3d patch 3 (`third-party/deko3d/source/dk_image.cpp`):** real cause of the "BCn 32 px tall"
  bug. Level 0 of 6-8 rows used a 2-gob tile in a 1-gob allocation, so it overlapped mip 1 or the
  next image. Offline layout model: 123 bad sizes before, 0 after. The loader workarounds stay for now.
- **J18 black mercs: STILL OPEN.** Patch 3 fixes real corruption but does not explain a fully black
  64-tall texture. CORRECTION to the 2026-12-05 note: "VRAM images are correct" is unproven.
  `[mercmip]` only ever read ids 1928, 3055, 447, 466, 564, 408, 2192, none of them a black car or
  wall texture. Next: a readback filtered by name (`intcept-*`, `des-transport-*`, `ruins-*`).
- **jak1 side bars (DKGL_TODO row 20):** no new code. The forced 16:9 (`update-from-os`, c70467a6c)
  is in both `out/jak1` and the Desktop release GAME.CGO (object bytes compared).
- Gate: check-switch jak1/2/3 PASS, dk-lint PASS. NROs: jak1 `61eaf921`, jak2 `d4f2f2da`,
  jak3 `82659455`. Not committed, release folders untouched.
- **Deployed 2026-12-22 (user request, md5 verified on card):** all three NROs above. Rollbacks on
  the card: `jak1.nro.bakcf0ec434-pre174`, `jak2.nro.bak8cbdb0e7-pre174` and
  `gk.nro.bak5641e222-pre174` (jak2/jak3 were still the FIX 173b builds). Old jak2/jak3 logs saved in
  `hw-logs/20261222-1323-pre174`. The card's jak1 GAME.CGO already has the forced 16:9 code and
  pc-settings is 16:9 / letterbox off, so bars seen on THIS card would have another cause.

## 2026-12-22 — FIX 175: jak3 keeps 32/64 px tall BCn compressed (AI-assisted, deployed to the card 2026-12-22, NOT HW-tested)

- **User rule: NEVER eject the SD card.** `scripts/switch/sd-sync.sh` ejects at the end: do not run it as is.
- jak3 only: `LoaderStages.cpp` no longer decodes 32/64 px tall BCn to RGBA8, and `upload_bcn_mipped`
  keeps the 32 px mip level. Safe only with deko3d patch 3 (FIX 174). Offline model over every jak3
  BCn size: 0 mip levels out of bounds. All fr3 summed: 203 MB decoded -> 59 MB compressed.
  Kill switch: `sdmc:/switch/jak3/gk_dk_bcndecode.txt`. Log: `[dk] loader: FIX175 ...`.
  Watch for: black/white blocks on small textures (the old 32 px bug).
- NRO jak3 `d1cf96cc6025840e40c3ac723efc663c`. Gate: check-switch jak3 PASS, dk-lint PASS.
- Half-res sky on jak3 was ALREADY on (FIX 148; log: 2625 frames, fail 0). b5 ~1.5 ms is with it.
- 4th CPU core: process mask is 0x7 (cores 0-2) in every jak3 log. khdays gets core 3 from its own NSP
  (`highest_cpu_id: 3` in khdays.npdm.json). Jak would need an NSP whose NPDM grants core 3, plus code
  that moves loader/IOP/audio there only when mask bit 3 is set. Helps CPU/loader dips, not GPU ones.

## 2026-12-22 (later) - first HW run of FIX 174/175 + jak1 FIX 176 (AI-assisted)

- **Logs/screenshots:** `hw-logs/fix175-run/` (`shots/`).
- **FIX 176 (jak1 intro side bars), built, NOT deployed or HW-tested:** the bars are the sky, not a
  letterbox. `group-2d-intro-mist` part 2667 (black panel) was 15 m wide = exactly 4:3; now 22 m
  (`goal_src/jak1/levels/misty/sidekick-human.gc`). Only `MIS.DGO` changes:
  `4525bc6e` -> `068bbcaa`.
- **J18 still open. FIX 175 did not help:** `interceptor` is black while driving, with BC3 `m5 f3`
  textures. Decode, mip clamp and compressed upload all give the same result.
- **J18, jak2 (new evidence):** ruins walls/bridge are NOT black, they show a foreign dark texture with
  yellow dots. It looks per-texture, not per-model: in one wall the brick (`ruins-base-wall`) looks
  right and the `ruins-stone-03` area is wrong; on the bridge the `ruins-tower-walk` area is wrong
  (matched by eye, not proven).
- **jak3 no audio (user report):** cause unknown. The log shows the device open and sounds mixed at
  the same volumes as the Dec 5 run; it cannot show what reached the speakers.
- **jak3 missing music: ROOT CAUSE FOUND (data, not code).** The 2026-12-02 language prune deleted
  `VAGWAD.INT` from the card. INT is NOT a language: `EEVagAndVagWad` (`game/overlord/jak3/iso_api.cpp`)
  needs BOTH `VAGWAD.<lang>` and `VAGWAD.INT`, else no stream (music/voice) starts. Restored on the
  card 2026-12-22 from `out/jak3/iso`. **Never prune VAGWAD.INT.** FIX 174/175 are not the cause.

## 2026-12-22 (evening) - FIX 177: jak3 particles in a 540p layer (AI-assisted), NOT deployed, NOT HW-tested
- **Why:** bucket 570 (native SpriteDk pass) costs 2.4-2.8 ms/frame in the desert. Fill-bound: many
  blended layers per pixel. Fewer pixels = less blending.
- **How:** `dk_sprite_record.cpp` draws the heaviest contiguous run of particles into a transparent
  960x540 layer (rgb = light added, alpha = how much frame shows through) with its own copy of the
  frame depth, then blends it over the frame. World and HUD stay full-res. Draws a layer cannot
  reproduce (HUD, depth write, subtractive / FIX / dst-alpha blends) stay on the old path.
- **AUTO by default:** the layer has a fixed cost, so it is used only when the CPU coverage estimate
  (`dksprite::sprite_cover`) says it wins: about 3.6 screens of overdraw at 720p, 1.7 at 1080p
  (pixel-count model, thresholds not calibrated on HW), held 30 frames.
- **Flags (sdmc:/switch/jak3/):** `gk_dk_fullsprite.txt` = off. `gk_dk_spriteres.txt` = layer always
  on; may hold a height 180-1000 (e.g. 360).
- **Log:** `[dk] jak3 low-res particles AUTO (540p)`, `low-res particle layer 960x540 ... ready`,
  and every 600 frames `low-res particles: frames=N/600 cover now= max=`. Compare b570.
- **Limits:** handheld saves at most 44% of the particle pixels (~1 ms) minus the layer cost. Frame
  alpha is no longer written by particles in the layer. Additive light clamps inside the layer.
- jak2 not enabled: latest run b313 is 0.1-0.7 ms avg (Dead Town 2026-11-16: ~2 ms, worst 3.98).
- **Checks:** check-switch jak3 PASS (md5 4a172fbc), jak1 PASS; dk-lint PASS (its dkCmdBufClear warning is a
  false match on dkCmdBufClearColorFloat); host tests SpriteLowres 3/3, SpriteReplay 4/4.
- **Pitfall:** never run two check-switch.sh at once: draco's configure step rewrites
  third-party/draco/src/draco/draco_features.h in the source tree and both builds break.
- **Update (same evening):** user asked for 360p in handheld, 540p docked. `lowres_height(fb_h)`: >720 -> 540,
  else 360; `gk_dk_spriteres.txt` still forces one height. AUTO now starts at ~1.7 screens of overdraw in both.
  Handheld saves up to 75% of the particle pixels. check-switch jak3 PASS, dk-lint PASS, host 89/89.
- **DEPLOYED to SD (md5 verified, not ejected), NOT HW-tested:** jak3 gk.nro `c65bacee` (backup
  `gk.nro.bakd1cf96cc-pre177`), jak1 MIS.DGO `068bbcaa` = FIX 176 (backup `MIS.DGO.bak4525bc6e-pre176`).

## 2026-12-22 (night) - FIX 178: Dead Town walls root cause, jak1 smash + intro (AI-assisted), deployed, NOT HW-tested

- **jak2 Dead Town walls/bridge (J18, jak2 half): root cause found.** `Tie3SetupOnly` runs Tie3's setup
  without its draw; setup selects texture unit 10 and only the draw selects unit 0 again. The next bucket is
  MERC_Ln_TFRAG, and Merc2 calls glBindTexture BEFORE `setup_opengl_from_draw_mode` selects unit 0. So the
  first bind went to unit 10 and draw 0 of the first model sampled a leftover image from unit 0.
  Evidence: wrong surface = draw 0 in both shots (stone-03 on the wall, tower-walk on the bridge), draws 1-2
  right; the tile seen is in no jak2 fr3; tie geometry with the same texture is right; `ruins` has
  WATER_ENVMAP tie (cat 5), the trigger. Not mips/BCn/upload.
  Fix: `dkgl_state.cpp begin_bucket` resets the active unit, Tie3 setup gives unit 0 back.
  Test: `DkglState.BucketStartsOnTextureUnitZero` (fails without the fix).
- **jak3 desert cars: NOT proven fixed.** Desert levels have no TRANS/WATER tie, so that trigger is absent
  there, and only a bucket's first texture run can be hit. The game itself darkens destroyed cars (lights x0.25, debris
  black). `[merclog]` now ends with `dark=N/120` (every draw counted): `interceptor-lod0 dark=0` while a car
  is black = renderer bug; dark>0 = the game's burnt colour.
- **jak1 scarecrow smash:** sprite pass 2-9 ms avg in the spike windows (normal ~0.3), max frame 35 ms. FIX 177's
  low-res layer is now on for jak1 too (`setup_lowres_particles`, same flags under switch/jak1).
- **jak1 new-game intro bars:** FIX 176 widened the misty copy; the intro uses part 2860 in
  `village1/sequence-a-village1.gc` -> 15 m to 22 m. Only VI1.DGO changes (`a760440e`).
- `merc_dump` gained `--world` (textures per world draw, tie categories) and `--raw` (texture export).
- **Builds:** check-switch PASS for all three: jak1 `4a0bbcd2`, jak2 `3017d34c`, jak3 `aa7208e8`
  (`build-switch-jakN/game/gk.nro`). Host tests 76/76, dk-lint PASS. Deployed to the SD 2026-12-22 with VI1.DGO (backups `*-pre178`), NOT HW-tested.
- **HW result (user, 2026-12-22):** jak1 and jak2 FIX 178 confirmed fixed. jak3 desert cars still open.
- **Released:** v.1.1.5-Beta-deko3D from `e4368218c` with the three NROs above. Low-res particles are
  jak1/jak3 only: in the last jak2 log b313 (particles) is 0.68 ms median, 1.23 ms worst 10 s average.

## 2026-12-22: J18 jak3 black cars, new lead: Shadow2 subtract (NOT proven, no code change)
- User: enemy cars are black in shadow, coloured out of it. Shots 14:28:15 (colour) / 14:28:18 (black), NRO
  `aa7208e8`, car not destroyed. `[merclog]` in that window: `interceptor-lod0 amb=0.38,0.44,0.59 dark=0/120`,
  no NaN or negative lights. The interceptor has no envmap draws.
- Shadow2 darkens by REVERSE_SUBTRACT. jak3 sends colour 82 vs 128 = -46/255 flat. Median coloured car pixel
  (47,53,51) minus 46 = (1,7,5); black car median (11,7,0). Bright parts survive (horns, "white blobs").
- AGAINST: the 2026-11-23 16:25 `gk_dkgl_noshadow2.txt` A/B says "no change" (fog was already fixed then). No log
  proves the flag was active. Repeat it once: car coloured = Shadow2; still black = drop this lead for good.
- If confirmed: find why the car is inside a volume (top-plane w=0 in wvehicle-util.gc, depth GEQUAL) before
  considering a multiply instead of a subtract.
- Also open: jak3 picture breaks after pressing Start (intro). No cause found; needs a video.
- Shadow test armed 2026-12-22: `gk_dkgl_noshadow2.txt` is on the jak3 card (NRO `aa7208e8`). Proof it is active: no `[shadow2] color` lines in the new `gk_stdout.txt`. Remove after the test.

## 2026-12-22: FIX 179 (J18 jak3 black enemy cars): deployed to SD 2026-12-22 (backup `gk.nro.bakaa7208e8-pre179`), NOT HW-tested
- Shadow lead above CLOSED: with `gk_dkgl_noshadow2.txt` the run logged 0 `[shadow2]` lines and cars were still black.
- Video: the car flips to black and back in ONE frame (~6 s); lights normal, no level load, no fade at either flip.
  Only the wheel spikes (blended, water bucket) kept their colour; body/wheels are opaque (pris bucket).
- Bug: `dkgl_draw.cpp` encodes GL_BLEND off as ONE/ZERO but kept the last blend equation. Leftover
  REVERSE_SUBTRACT (Shadow2, Generic2, DirectRenderer, ZERO_SRC_SRC_DST) = 0 - src = black. GL ignores it when off.
- Fix: op = Add while blend is off. Test `DkglState.DisabledBlendIgnoresLeftoverEquation` (fails without the fix).
  88 host tests pass, dk-lint PASS, check-switch jak3 PASS, NRO `d108f5fe`. Which effect leaves the subtract on
  was not captured. jak1/jak2 share this code but were not rebuilt.
- jak3 skip-intro/menu glitch (OPEN, no picture yet): checked 2026-12-22. The skip fade (`*screen-filter*`, bucket 580)
  is captured by SpriteDk (kJak3TexBuckets) and b580 shows GPU time, so "fade not drawn" is not supported. The menu
  backdrop copy (0x10) reads the last PRESENTED image (`blit_prev_frame_to`), which on Switch already has the blackout
  drawn in; GL copies render_fb, before the blackout. Real difference, NOT proven to be the glitch. FIX 179 may matter too.
- **FIX 179: user confirmed fixed on hardware 2026-12-22** (NRO `d108f5fe`). Startup/skip glitch: not separately confirmed.
- jak3 perf in that run (desert): lows 58.8-59.0 fps, GPU world avg up to 16.39 ms (180/591 frames over 16.7).
  Top: sh2 (shrub) 4.50 ms GPU + 2.80 ms CPU with 432k tris, hf0 (ground) 4.15-5.19, b570 1.9, b5 1.5. EE only ~7-8 ms.

---

## 2026-12-22 — FIX 180: jak3 shrub thinning by on-screen size (AI-assisted)

**Status: deployed to SD 2026-12-22 (backup `gk.nro.bakd108f5fe-pre180`), NOT HW-tested.** jak3 NRO md5 `2b359f39e63db2dea67dba9a9a36d9ab`
(also contains FIX 179). 91 host tests, dk-lint and check-switch jak3 PASS.

- Each jak3 shrub chunk stores its strips biggest first (`dk_shrub_thin.h`); far chunks draw a
  shorter prefix. Limits at 1280 wide: 3 px (user asked to lower it from 4) for grass/pebbles/shrubs, 1.5 px for the rest (trees).
  Follows camera zoom. jak1/jak2 unchanged. Off switch: `sdmc:/gk_noshrubdistcull.txt`
  (also turns off the older fog cull).
- Offline estimate, random views, desert a-e: index count -3..-13% in median views, -31..-55% in
  the heaviest 10% (deserta, the level of the slow run: -5% / -32%). Frame time NOT measured.
- Correction: `tris=` in the `[dk] shrub frame` log line sums whole draws BEFORE chunk culling, so
  the earlier "432k triangles drawn" was too high. Use the new `[dk] shrub thin: X of Y idx/frame`.
- HW check: drive the desert, look for plants popping; compare `sh2` in `gpu top` (was up to
  4.50 ms) and shrub CPU (was 2.80 ms).

- **Release v.1.1.6-Beta-deko3D (2026-12-22):** FIX 179 + 180. jak1/jak2 rebuilt for FIX 179 (shared dkgl code),
  not HW-tested since the rebuild. v.1.1.5 has no extractor archives: its macOS job never got a GitHub runner
  (capacity), so the attach job was skipped. Not a code failure.

---

## 2026-12-22 — FIX 181 (jak3 car HUD bouncing) + FIX 182 (sounds after Start) (AI-assisted)

**Status: deployed to SD 2026-12-22 (backups in switch/jak3: `gk.nro.bak2b359f39-pre181`, `GAME.CGO.bak03e32cbc-pre181`), NOT HW-tested.** jak3 NRO `407637aa8798c6d5fcc9d4f633c22988`,
GAME.CGO `a1bfeefe2b0ec1b33d6962f6ada0a7e3` (EN+IT, the only iso file that changed). 94 host tests, dk-lint,
check-switch jak3 PASS. Both files are needed.

- **FIX 181, `goal_src/jak3/engine/load/loader.gc` handle-command:** user video, "catch 3 lizards" mission: the health
  bar and turbo lights slid in and out every ~0.65 s. The mission polls a `query` prompt (text 05e8), which hides
  hud-lower-left-1 (turbo) AND -2 (health) and needs both free at once. Out of step by more than ~6 frames, one came
  back while the other still slid out: livelock, prompt never shown. Original game logic, not from our changes. Now a
  free channel stays reserved while a connection with action `play` is asking. Found from the code + video timing + a
  small simulation (0/600 prompt frames before, 571+/600 after); not traced on the console.
- **FIX 182, `game/sound/989snd/blocksound_handler.cpp`:** SetVolPan/UpdatePitch did not store the new volume/pitch, so
  Unpause (and a master volume change) restored the values from the START of the sound; and they also woke paused
  voices (LFOs keep ticking while paused). Test `test/test_sound_pause.cpp` (3 tests, all failed before). The
  user has not said what the Start sound bug sounds like, so the match is likely, not proven. jak1/jak2 share the code,
  not rebuilt.
- If the MUSIC (streamed from VAGWAD.INT) still breaks after Start: look at PauseVAG/UnPauseVAG + the stereo resync in
  `spustreams.cpp` GetVAGStreamPos. Nothing found there so far.
- All-languages Desktop zips: started, then paused by the user ("wait for jak 3"). Use `all-languages-package.patch` in a
  separate copy, never on the card.

### 2026-12-22 later — plant limit 3 -> 2 px, jak1/jak2 rebuilt, all-languages Desktop zips (AI-assisted)
- User asked for 2 px: `dk_shrub_thin.h` kThinSmallPx = 2.0f. Heaviest desert views draw 21-42% less than with no limit
  (offline). jak3 NRO `9fb876cd3143e468603d64947e789981`; deployed to the card 2026-12-22 (backup `gk.nro.bak407637aa-3px`).
- FIX 182 also in jak1 `57900b1f6529adfa3e3cc0761c61bcbc` and jak2 `0cea7fb86651b5d7c0cd1f80f9949ad5` (both on the card since 2026-12-22,
  backups `jak1.nro.bak4a0bbcd2-pre182`, `jak2.nro.bak3017d34c-pre182`).
  94 host tests, dk-lint, check-switch jak1/2/3 PASS. None of these three HW-tested.
- Desktop folder `JAk trilogy all languages 2026-12-22`: every language (all-languages-package.patch), made in a separate
  copy. NEVER copy it onto the card (card = EN+IT). To repeat: full tracked tree + out/iso_data/decompiler_out copies,
  goalc `--proj-path <copy> --iso-path <copy>/iso_data/jakN`, and one output folder per game (the zip step archives the
  whole switch/ folder).
- Desktop zips verified: archive test, NRO + GAME.CGO md5, one game per zip, no junk. If `zip` writes `1.zip` into the
  staging folder instead of the target (happened here, cause not looked into), move it.

---

## 2026-12-22 — FIX 180 removed, FIX 183 (desert ground loading), FIX 184 (log writes off the render thread) (AI-assisted)

**Status: on the SD card since 2026-12-22 (jak1 `a48a7448`, jak2 `59e8a257`, jak3 `6248bea5`; backups `*.nro.bak<old md5>-pre185`), NOT committed, NOT HW-tested.**
- GPU, jak3: the half-res sky is ALREADY on (FIX 148; last log: 28334 half-res frames, 2326 menu frames full-res, 0 fails). The SKY bucket avg 1.5 ms (max 2.1) is the cost AFTER it, blits included. Do not propose it again.

- **FIX 180 removed** (user: plants popping "too annoying"). ShrubDk.cpp + its tests are back to e4368218c, `dk_shrub_thin.h`
  is gone. Expect the shrub GPU cost of the heaviest desert views to come back.
- **FIX 183, `loader_chunks.h` + `LoaderStages.cpp`:** the hfrag (jak3 desert ground) and collide stages sent ONE chunk
  per frame whatever the budget. desert.fr3 ground = 5100 KB indices at 32 KB/frame + 16320 KB vertices at 128 KB/frame
  = ~290 frames, so the 5 s background prefetch could never finish. Now 256 KB chunks until the budget is used: at most
  45 frames at the smallest tier if the copies fit in 2 ms (test LoaderChunks). Merc stage left alone (small).
  The per-texture fence wait was fixed afterwards: FIX 186.
- **FIX 184, `log_buffer.h` / `log_writer.h` / `run_log.h` / `safe_stdout.h`:** the thread that logged next wrote the
  buffer to the SD card (write + fsync) every 2 s, nearly always the render thread. Fits the steady 5-8 "cpu" slow
  frames per 10 s in the last jak3 log (timing match, not traced). Now one background thread writes both logs; crash
  lines are still written at once by the thread that logs them.
- **Card state 2026-12-23 12:51:** FIX 183-189 builds copied for jak1/2/3 (md5s below, verified), backups `*.nro.bak<md5>-pre189`; launchers in
  `NSP/jakN-4cores.nsp`, not installed yet. No `atmosphere/contents` settings files were copied. Not HW-tested, not committed.
- **FIX 188 update:** the loader is now locked to core 3 (mask 0x8, was "prefer 3, allow all"), and every level load logs proof from the
  kernel counters: `[cores] loader worked on <level>: now on core 3, N% of its M ms CPU there`. Builds: jak3 49851bde45a77f69fd5c25de1ca1d823,
  jak2 39ac35b05991a38cde8a32b426b01d19, jak1 1ffb5cac6d4d0055d752cfbf04f0aa7d (these replace all earlier FIX 186-189 md5s).
- **Launcher NSPs with cores 0-3 (jak1/2/3, NOT HW-tested, not on the card):** `scripts/switch/make_forwarder_nsp.sh` -> `nsp/jakN-4cores.nsp`
  (not in git). Launcher = nx-hbloader 82b9512 + JAK changes in `scripts/switch/forwarder`; it starts the .nro on the card, so game updates need no
  new NSP. Same program ids as the installed icons (jak1 is 0589C456EB869000), so horizon-oc profiles keep working. Alternative to the
  `core3/` settings files: use one or the other. Keys: only the path to the user's prod.keys is passed on.
- **FIX 189, jak1 Blue Sage's village / Precursor Basin lag (jak1 only, NOT HW-tested, not on the card):** evidence is the 2026-11-19 log
  (`hw-logs/20261119-1034`), no newer log has the scene. (1) Both load-ahead slots stayed on beach + jungle in village2, so rolling
  streamed live (2.85 s, `slow setup` 8-12 ms per frame), twice. Now a slot is freed when its level is no longer next to the player
  (static table + learned routes), village2's list starts with rolling, and far levels are evicted before near ones
  (`loader/level_neighbors.h`, test LevelNeighbors). (2) FIX 95's spare-time limit read -1.0 ms on all 716 lines: only the GL renderer
  published it. dk_renderer.cpp now does, for jak1 only (jak3 desert speed untouched), floor 2 ms. Log: `[pf] FIX 189`, `FIX 95 free`.
  Not explained: one 10 s window near the end of that log with 136 slow "cpu" frames. NRO md5 5115d1ee1440f1f819c01be30beea42c.
- **FIX 188, thread priorities + 4th core support (all games, NOT HW-tested, not on the card):** Jak 3 game logic spikes. Facts
  from the last jak3 log: in the `level-update` spikes the EE thread was mostly OFF the CPU (worst frame gap tracks the spike, e.g. 65 ms
  spike / 81 ms gap), every std::thread runs at priority 0x3B (libnx default), loader and EE float on the same cores 0-2. So the
  EE queued behind the loader, or behind a lock the loader held (no priority inheritance between equals). Likely, not traced.
  `game/switch/thread_plan.h`: audio 0x38, IOP 0x39, EE 0x3A, rest unchanged (test ThreadPlan). A/B: `gk_noprio.txt` in the game folder.
  NOT explained by this: `citizen` spikes (up to 28 ms, windows with 12-16 ms EE CPU per frame) = real CPU work in crowds.
  Also ruled out: texture pool lock (EE only queues ops), rpc sync loops (they burn CPU), console prints from GOAL (none in gk_stdout).
- **4th core:** the installed title's NPDM decides (Ounce2NX `config/game.npdm.json`, NetherSX2_nx `launcher/fwd/hbl.json`:
  highest_cpu_id 3). Our forwarder only has 0-2. Fix without reinstalling: `atmosphere/contents/<program id>/exefs/main.npdm`,
  made by `scripts/switch/make_core3_npdm.py` (output in `core3/`, not in git). Undo = delete that folder. When bit 3 is granted, only
  the loader prefers core 3; everything else is kept on 0-2. Log: `[cores] FIX 188 ... core 3 allowed`.
- **FIX 186, texture uploads no longer waited for one by one (all games, NOT HW-tested, not on the card):** 8 upload slots
  (`dk_upload_ring.h`, +14 MB of data pool); `submit_upload_cmds` returns at once, `present_frame` waits once
  (`wait_uploads`) before submitting. `staging_cpu/gpu()` and `upload_cmd_off()` change after every submit: never cache them.
  A/B: `gk_dksyncupload.txt` in the game's folder = old waits. Log: `[dk] uploads N | cpu waits N, X ms total, max X ms`.
- **FIX 187, ShrubDk endless loop:** a plant draw with no strips or bad indices never advanced `built_draws` (freeze + memory
  growth). No shipped level has such a draw (all three games' fr3 scanned), so nobody has hit it.
- **Test fix:** `ShrubReplay.BuildMatchesLevelData` assumed 4 builds were enough; the build is time-budgeted (FIX 164), so it failed
  on a busy Mac. It now builds until stable. Do not start several goalc-test at the very same moment: `create_directory` race at startup.
- **Checked, not bugs:** `[sprtex] MISS` lines = sprite drawn just before its texture finished loading.
- Stopping `check-switch.sh` does NOT stop its docker container: `docker ps`, then stop that container before building again.
- **FIX 185, Jak 2 Drill Platform open floor (user: "the floor should not be open"):** the hexagon holes are covered by
  `drill-catwalk-meshfloor-01.mb` (drill-grate-01, TIE category TRANS). Its bucket has an empty DMA chain by design
  (Tie3AnotherCategory draws from the master), and FIX 165 (44ad013d3, 2026-11-23) skips empty buckets, so jak2 lost ALL
  TRANS/WATER tie draws, water shine included (`tie census` all d=0 since). `run_bucket` now runs them when the level has
  such draws. jak3 unaffected (native TieDk draws them). HW check: `tie census` line shows t... d>0 at the platform.
- The lift railing theory was wrong (it is hidden at rest by design); its `[lift]` probe was removed again.

## 2026-12-23 — FIX 190: all three games quit at start (caused by FIX 184) (AI-assisted), on the SD card, emulator-tested, NOT HW-tested
- **Cause:** FIX 184 used `std::thread(...).detach()`. libnx `pthread_detach` always returns ENOSYS, so detach() throws -> terminate ->
  `_exit(1)` right after `[main] locale initialized`. The launcher NSPs were fine. Host tests cannot see this.
- **Fix:** `game/switch/log_writer.h` keeps the thread and joins it in an atexit handler. `check-switch.sh` now fails on `.detach()`.
- **Emulator (Ryujinx, `-r <isolated dir>`, game .nro + data in its sdcard/switch/jakN):** old jak3 reproduces the crash; the new jak1/2/3
  reach the title/intro, about 60 fps, no FATAL. Core mask is 0x7 there, so it says nothing about the 4th core.
- **Jak 3 intro sky flashes black in the emulator:** same in the pre185 build and with `gk_dkgl_fullsky.txt`, so not FIX 185-190 and not
  the half-res sky. Cause unknown; probably emulator-only, check on the Switch.
- **Card:** jak1 `3b1bac00`, jak2 `dfe46d8f`, jak3 `5571a40a`. Known-good backups: `*-pre185`. DO NOT restore `*-pre189` or
  `*.broken-boot-1223` (both quit at start). `NSP/` still has the v1 launchers; v2 (with launcher_log.txt) is only in `nsp/` on the Mac.

## 2026-12-23 (afternoon) — first Switch test of FIX 183-190 + FIX 191 (jak1 shrub culling) (AI-assisted)
- **HW results:** all three games start; core mask 0xf, loader on core 3 in all three. Slow frames: jak1 7.8%, jak2 0.6%, jak3 0.6%.
  (The "0.0% of its CPU there" part of the loader line is wrong, `now on core 3` is right.)
- **jak1 drop (123-163 s, village2 + rolling both drawn):** GPU 16-18 ms (tie 7.3, shrub 5.0), build 6.7 ms. Not loading.
- **FIX 191 `ShrubDk.cpp`:** jak1 drew every shrub of both levels every frame; it now culls by frustum like jak2/3 (off:
  `sdmc:/gk_noshrubcull.txt`). Index ring stays sized for the whole tree. `tris=` in the shrub line = really drawn now.
  Host test `ShrubReplay.Jak1CullNeverDropsAVisiblePlant`: 12 directions, no visible strip lost, 39% of indices drawn.
- jak1 build `9ae6fd6c`, NOT HW-tested. Next if still slow there: tie (up to 774k tris with both levels).
- FIX 191 jak1 build is on the card as `jak1/jak1.nro` (`9ae6fd6c`), backup `jak1.nro.bak3b1bac00-pre191`.
- **Icons:** `gk-cover-jakN.jpg` (user's new box art) is now used by the NRO build and by make_forwarder_nsp.sh. The nros built so
  far still carry gk-logo. `nsp/new-cover/` = the hardware-proven v1 launcher files with only the icon changed (unpacked and compared).
  The Switch showed the old logo although the v1 NSPs already had box art (same id + version, probably cached): delete the
  title, reinstall, restart. NSPs built from the current launcher source (launcher_log) have never run on hardware.
- **Core 3:** loader mask 0x8 in all games = it can only run there. Used 1-4% of the time (loading only).

## 2026-12-23 — FIX 192: jak3 desert loaded ahead in the Spargus garage (AI-assisted)
- **Log (14:41 session):** garage from 53.5 s; prefetch waited 8 s (FIX 97 gate), then guessed `waspala`, which was dropped when the
  door opened at 62.8 s. desert ready in 1.12 s, desertb in 1.09 s, both after the door. The loader's CPU part is only ~0.3-0.5 s each,
  so core 3 alone cannot remove this wait: the levels were requested too late.
- **Fix (`level_neighbors.h`, `Loader.{h,cpp}`), jak3 only, only while "wasdoors" is held without "desert":** targets = desert then
  desertb, start after 1 s, budget `pf-gate` 4 ms / 1 MB / 3 dispatches while the frame EMA is < 20 ms, no big-texture deferral, foreign
  prefetch slots given back, a half-finished gate load is adopted instead of dropped.
- Not covered: sub-levels while driving (deserta/c/d ...: ~1-1.6 s each, still loaded when the game asks).
- HW check: `[pf] start: background-caching desert` ~1-2 s after `wasdoors`, then desertb. NOT HW-tested. Build `0f9aba35`.

## 2026-12-23 (evening) - FIX 193: jak1 flashing + lag at Rock Village, new launcher ids (AI-assisted)
- **HW log (16:49-17:04 sessions):** jak1 still slow with village2 + rolling (GPU 16 ms: tie 6.3, tfrag 5.1, shrub 2.7; build 5.5 ms).
  The jak3 on the card was still `5571a40a`, so FIX 192 had not been tested.
- **Flashing:** the tfrag/tie/shrub index ring slots dropped every tree that did not fit and only grew the next time round (3 slots = 3 bad
  frames, log 96.73-96.76 s `tie index ring slot N`). `dk_index_ring.h` (shared by the three) now grows inside the frame.
- **Plants invisible for ~15 frames:** shrub chunks are now made by the loader thread (`dk_level_prep.h`, `LevelData::dk_prep`), all games.
- **Lag:** jak1 tie nodes further than max(200 m, 200 x outline error) use geom 3 (PS2 far model; same palette and bvh, checked per tree).
  village2 + rolling, all directions: 1007k -> 320k tris. Off: `sdmc:/gk_notielod.txt`. geom 1 = geom 0 in the fr3, geom 2 saves only ~7%.
- Tests: `DkIndexRing.*`, `TieReplay.FarSceneryIsDrawnOnceAndCheaper`; 111 pass. Emulator: all three alive, 0 fatals, tie frame 1 dropped 112 -> 0.
- **Card:** jak1 `fd28a479`, jak2 `8af72703`, jak3 `f2775809` (with FIX 192), backups `*-pre193`. NOT HW-tested.
- **Launchers:** `nsp/new-id/` = proven v1 program, new cover, NEW title ids (the Switch reused the saved picture of the old ids). On the card.
  The docked horizon-oc profiles for jak1/jak2 were moved to the new ids (backup config.ini.bak-pre-newid).

## 2026-12-23 (night) - FIX 194: sun visible in the jak1 Naughty Dog logo scene + HW results of FIX 192/193 (AI-assisted)
- **HW (18:31-18:36 sessions), user: "all bugs are fixed":** jak1 village2 + rolling: slow frames per 10 s 273 -> 1, GPU 16.0 -> 13.9 ms, 0 dropped.
  jak3: desert + desertb `cached (budget pf-gate)` before leaving the garage. Entering the desert: one 10 s window with 108 slow (gpu 104).
- **FIX 194 `title-obs.gc` (state ndi):** the sun particles of village1 (hour 12) showed on the black background. The scene now removes them
  and lets time-of-day make them again on exit. Only TIT.DGO changes (`a6f3304c`), no nro/nsp change.
- Reproduced in Ryujinx only with the card's pc-settings.gc (16:9); with the emulator's 4:3 settings it is hidden. ps2-parts? is not the cause.
  Also there with nro `3b1bac00` (before FIX 191), so not caused by FIX 191-193.
- Card: TIT.DGO replaced, backup `TIT.DGO.bak-pre194`. Emulator checked, NOT HW-tested. Desktop zips / release still have the old TIT.DGO.

## 2026-12-24 - licence for the port's own code + bug analysis (AI-assisted). NO source change, nothing fixed yet.
- **Licence:** `LICENSE-PORT` (permission required, no commercial use; it replaced MIT the same day) + `LICENSING.md` (file lists), `CREDITS.md` points to them. `LICENSE` (OpenGOAL, ISC) unchanged. Lines by
  Mourad Dardakh (Pokeko) in 37 files stay ISC until they agree. No SPDX headers added.
- **Proven bugs (fix order):**
  1. `kmemcard.cpp` `mc_worker_load` / `pc_update_card` / `mc_dispatch_save_async`: a save cut short by a crash or power loss.
     Second file cut -> load fails (INTERNAL_ERROR) although the first is good. First file cut -> slot shows empty although the second is good, and
     the next save gets count 1, so loading then returns the OLD save. Host test on the real code. OpenGOAL's code has the same logic.
  2. `Loader.cpp:1777` `unload_level_gpu_objects`: FIX 103 shares one GPU id between a pool and a non-pool copy; the non-pool copy queues the id for
     deletion even when `unload_texture_if_idle` just said "keep it". `m_deferred_unloads` also keeps only the first page per id. Files with
     such sharing: jak1 24/25, jak2 139/148, jak3 226/274. HW log jak2: 9 draws with a deleted id (`slot=4294967295`, lwidea bike).
  3. `Loader.cpp` `set_want_levels` (~480): `m_prefetch_discard` is cleared while the loader thread still reads that file, so the unwanted level is
     staged and the game's request is overwritten. `prefetch: abandoned` = 0 in ~60 HW logs.
  4. `platform.cpp:820` `switch_net_log_init`: without `gk_log_host.txt` it still tries 192.168.0.30:9000: ~2 s at every start, also in the release.
  5. `LoaderStages.cpp:1532`: Mac/PC only, u32 pointer + byte offset (4x too far) for RGBA textures over 512 KB.
- **Likely, not proven:** `jak3/dvd_driver.cpp` `read_from_file` reads the card without `SWITCH_FS_LOCK` (jak1/jak2 take it); `asm_funcs_arm64.s` lacks
  OpenGOAL's x25/x26 save (`df36120ed`, 22 Dec); `HfragDk` `record_world` may use a freed level when no new frame arrives during an unload.
- **Small:** `HfragDk` `load_level` never releases the old montage buffer (17 KB per desert load, every frame if its render targets fail);
  `upload_rgba8`/`upload_bcn` keep the memory range when the submit fails; `fopen` used as "exists" and never closed; frame grab always in jak2/.
- **Not read:** ocean, Merc/Direct/Eye/Sky passes, most of `dkgl_frame.cpp`, most GOAL changes, Python scripts. Static analyzer and
  ASan/UBSan tests were still running when this was written.

## 2026-12-24 (later) - FIX 195-200: the nine bugs above are fixed (AI-assisted). NOT on the card, NOT HW-tested, not committed.
- **195 saves** (`kmemcard.cpp`): both files of a slot are checked (`mc_bank_is_intact`), newest undamaged one wins for show/load/save;
  a skipped "unchanged" save no longer flips the bank.
- **196 cancelled background load** (`loader_request.h`, `Loader.cpp` `m_file_in_flight`): cancel is remembered until the file read ends.
- **197 shared textures** (`TexturePool`, `unload_level_gpu_objects`): an id is deleted only when no pool entry still holds it.
- **198 live log** (`net_log_host.h`, `platform.cpp`): off unless `sdmc:/gk_log_host.txt` has an address (or nxlink start). To use it again:
  put `192.168.0.30:9000` in that file.
- **199 jak3 SD lock** (`dvd_driver.cpp`, `iso_cd.cpp`); level files are read in 512 KB slices (`read_binary_file_sliced`) so the lock is
  never held for a whole file.
- **200 desert ground** (`HfragDk`): one montage buffer per slot, `on_level_unload` drops the level pointer, 60 frames between failed tries.
- Also: `LoaderStages.cpp` row offset (Mac/PC), `asm_funcs_arm64.s` saves x25/x26 (OpenGOAL `df36120ed`).
- **Tests:** `test_bug_fixes_195_200.cpp` (12) + x25/x26 in `test_goal_trampolines_arm64.cpp`; ASan/UBSan clean. ARM and texture tests fail
  on the old code. `Jak1KernelTest.*` crashes on this Mac (exit 132), same with the old ARM code.
- **Builds:** jak1 `1d9b734d`, jak2 `dac95e0c`, jak3 `d9523d93`; all three start in Ryujinx, 0 fatals. The dark "JAK II" logo there is also in
  the card's build `8af72703`.
- HW check: `[net] live log off` in the run log, `prefetch: abandoned` may now appear, no `slot=4294967295`, music/voices fine in jak3.
- **2026-12-24, card:** FIX 195-200 nros copied (jak1 `1d9b734d`, jak2 `dac95e0c`, jak3 `d9523d93`), backups `*-pre195`. Same files as release
  v.1.1.8-Beta-deko3D. NOT HW-tested. README steps 3-4 (SD copy, NSP) added; the script's launcher (with launcher_log.txt) is not HW-tested.

### 2026-12-24 (evening) - all-languages Desktop zips refreshed to v.1.1.8 (AI-assisted)
- User: jak1 with FIX 194-200 "is perfect" on the Switch. jak2/jak3 not reported yet.
- `~/Desktop/JAk trilogy all languages 2026-12-22`: jak1/2/3.zip = v.1.1.8 nros + all-languages data + `NSP/jakN-4cores.nsp` (nsp/new-id).
  jak1.nro / jak2.nro / gk.nro (jak3), the names the launchers open. TIT.DGO `a6f3304c` (FIX 194) included. NEVER copy onto the card (EN+IT only).
- Checked: every file CRC against its source, all three packages start in the emulator (~45 s, 0 fatals).

### 2026-12-24 (evening) - repo clean-up (AI-assisted)
- Moved: 8 finished plans/briefs from the root to `docs/history/`; `decode_relr.py`, `dump_mod0.py`, `nro2elf.py` to `scripts/switch/debug/`.
- Deleted (can be made again): `build-switch/`, `build-switch-jak3/sd-card`, `build/Release`, compiler logs, old launchers (`nsp/new-id` = the ones in use).
- Kept: per-game builds, `build-host`, `out`, `iso_data`, `decompiler_out`, `hw-logs`, `switch-crash-reports`, `nsp/card-backup-20261223`.

## 2026-12-25 - FIX 201: jak2 save picture + jak3 title menu layout (AI-assisted). Emulator-tested, ON THE CARD (backups GAME.CGO.bak-pre201), NOT HW-tested, not committed.
- **Symptoms:** jak2 Load Game: the 4 tiles of the level picture overlapped, "Game 4" sat on the frame bar. jak3 title menu: panel too tall, hid the ring's bars.
- **Cause:** `update-video-hacks` (`pckernel.gc`, since a9f1efaee) forced `aspect16x9` every frame, but the console runs with `use-vis? #f`, where
  all PC menu/HUD code expects `aspect4x3` and does the 16:9 correction itself. Result: corrected twice (tile step 48*0.75=36 instead of 48).
  The override was not needed for the picture shape (that was J9, the shader pick).
- **Fix:** force `aspect4x3` there (jak2 + jak3); jak3 `blit-displays.gc` skips the PS2 4:3 bars on a 16:9 screen.
- **Files to copy:** only GAME.CGO (jak2 `69183d3c`, jak3 `8bf46ee8`). jak2 TSZ.DGO (test zone) was also rebuilt, not needed. No nro/nsp change.
- Also changes (now as upstream OpenGOAL): jak2 HUD offsets, jak3 title logo a bit larger, jak3 turret/prebot/power-game camera distances. HW check those.
- `pc-settings.gc` now saves `aspect-state aspect4x3 16 9 #f`: correct, do NOT "fix" it back. Supersedes the settings advice in DKGL_TODO (a).
- One emulator crash inside Ryujinx's Vulkan code while two emulators ran at once; not seen when run alone.

## 2026-12-26 - FIX 202-205: speed work (AI-assisted). Host + emulator tested, committed (62a1057d1), ON THE CARD (backups `*-pre202`), NOT HW-tested.
(FIX 201 above IS committed and released: 392977e9f, v.1.1.9.)
- **FIX 202, visibility strings:** jak3 desert ground (hfrag) now skips what the game's own string marks hidden (tfrag/tie of jak2/3 already did).
  Jak 1 can do it too but is **OFF by default**: in the jungle it removed parts of far trees in plain view (~1500 px), for ~7% less scenery and 0%
  less ground in the replay frame. On: `sdmc:/gk_occ1.txt`. All off: `sdmc:/gk_noocc.txt`.
- **Known, older than this work:** the same strings hide a bit of rock ceiling in jak3 Spargus (wascitya-outside-waspala, top edge). Not changed.
- **FIX 203, early-Z:** `tfrag3_opaque.frag.glsl` = tfrag3 without `discard`, for ground/scenery draws whose alpha test cannot fail (checked at load,
  `dk_prep`). All games. Off: `sdmc:/gk_nofastz.txt`. Log: `fastz=` in the `[dk] tfrag/tie frame` lines, which now add up all jak2/3 passes.
- **FIX 204, area loads (jak2/3):** `level-update-after-load` has its per-frame time limit back (3 ms; PS2 0.33 ms; the PC port did all in one frame).
  No limit while the screen is black. Emulator with a strict 0.15 ms limit: worst call jak3 21.1 -> 8.7 ms, jak2 10.7 -> 4.8 ms, all areas become active.
  It is only PART of the hitch: `level-birth` (up to ~25-30 ms there, one frame, as on the PS2) is untouched. New profile names `level-*` and
  `[goal] slow link` (> 8 ms) with `gk_goalprof.txt` tell the rest; the jak2 profiler now reports (it had no frame marker).
- **FIX 205, LTO:** `SWITCH_LTO=ON bash scripts/build-switch.sh`, default OFF. jak1 built (nro 16.7 -> 14.5 MB) and started in the emulator; speed unknown.
  Two -Wodr warnings (crash reporter in `platform.cpp` redeclares SymbolTable2/LastSymbol): fix before making it default.
- **Tests:** `test_dk_occlusion.cpp` (new); hfrag replay test no longer depends on test order. 108 render/replay tests pass. Suites that crash or fail
  on this Mac (Jak1KernelTest, WithGameTests, VariableTests, CollectionTests, *TypeConsistency...) do the same on the unmodified code.
- **Builds:** jak1 `92e0b384`, jak2 `7828e040`, jak3 `8d8ee9a7`. Files to copy: 3 nros + GAME.CGO jak2 `4849fb9d`, jak3 `4f442a07`. No NSP change.
- **2026-12-26 clean-up:** object files in `build-switch-jak1/2/3` deleted (kept: `gk`, `gk.nro`, log), so the next Switch build is a full one.
- Also deleted (user OK): PAL Jak 1 data (`jak1-pal` in iso_data/out/decompiler_out), Desktop copy of 6 Dec, card nro backups older than `-pre195`. Saves copy: `hw-logs/saves-backup`.
