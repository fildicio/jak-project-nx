#!/usr/bin/env bash
# (AI-assisted) Make the installable home-screen launchers (NSP) for Jak 1/2/3 with CPU cores 0-3 allowed.
#
#   KEYS=/path/to/prod.keys HACBREWPACK=/path/to/hacbrewpack scripts/switch/make_forwarder_nsp.sh [outdir] [jak1|jak2|jak3|jakx ...]
#
# Without game names: jak1, jak2 and jak3. Name games to build only those (e.g. ... jakx).
#
# The NSP only holds a small launcher (scripts/switch/forwarder, nx-hbloader 82b9512 + JAK changes) that starts
# sdmc:/switch/jakN/<game>.nro, so game updates never need a new NSP. No game data and no keys go into it.
# The keys file is only passed on as a path: never copied or printed.
# Ids changed 2026-12-23: the Switch kept showing the first picture it had saved for the old ids
# (0589C456EB869000 / 056600FFF1156000 / 052E968CF0489000), even after reinstalling.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="$ROOT/nsp"
GAMES=()
for arg in "$@"; do
  case "$arg" in
    jak1|jak2|jak3|jakx) GAMES+=("$arg") ;;
    *) OUT="$arg" ;;
  esac
done
[[ ${#GAMES[@]} -gt 0 ]] || GAMES=(jak1 jak2 jak3)
IMAGE=devkitpro/devkita64:latest
[[ -f "${KEYS:-}" ]] || { echo "set KEYS=" >&2; exit 1; }
[[ -x "${HACBREWPACK:-}" ]] || { echo "set HACBREWPACK=" >&2; exit 1; }
mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/jak-nsp.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

make_one() {
  local game=$1 id=$2 nro=$3 title=$4 w="$WORK/$1"
  mkdir -p "$w/exefs" "$w/control" "$w/nsp"
  cp -R "$ROOT/scripts/switch/forwarder" "$w/src"
  # Permissions: the official launcher's hbl.json, as an installed application (type 1, 39-bit address
  # space, like the khdays NSP that is known to start on the test console) with cores 0-3.
  python3 - "$w/src/hbl.json" "$w/app.json" "$game" "$id" <<'PY'
import json, sys
src, out, game, pid = sys.argv[1:]
d = json.load(open(src))
d["name"] = game
for k in ("title_id", "title_id_range_min", "title_id_range_max"):
    d[k] = "0x" + pid
d["address_space_type"] = 3
for c in d["kernel_capabilities"]:
    if c["type"] == "kernel_flags":
        c["value"]["highest_cpu_id"] = 3
    elif c["type"] == "application_type":
        c["value"] = 1
json.dump(d, open(out, "w"))
PY
  local icon="$ROOT/game/switch/gk-cover-$game.jpg"
  [[ -f "$icon" ]] || icon="$ROOT/game/switch/gk-icon.jpg"  # no jakx box art yet (placeholder)
  cp "$icon" "$w/control/icon_AmericanEnglish.dat"
  docker run --rm --memory 2g -v "$w:/w" -e "T=$title" -e "N=$nro" -e "L=${nro%/*}/launcher_log.txt" "$IMAGE" bash -euc '
    cd /w/src
    make RELEASE=1 DEFINES="-DDEFAULT_NRO=\\\"$N\\\" -DLOG_FILE=\\\"$L\\\"" >/w/make.log 2>&1 || { tail -30 /w/make.log; exit 1; }
    npdmtool /w/app.json /w/exefs/main.npdm >/w/npdm.log 2>&1
    elf2nso hbl.elf /w/exefs/main
    nacptool --create "$T" "fildicio (Switch port) / OpenGOAL" 1.0.0 /w/control/control.nacp
    chmod -R a+rwX /w'
  # No "choose a user" screen and no system save data (0x3025 StartupUserAccount, 0x3080 save sizes):
  # the games keep their saves on the SD card.
  python3 - "$w/control/control.nacp" <<'PY'
import sys
d = bytearray(open(sys.argv[1], "rb").read())
assert len(d) == 0x4000
d[0x3025] = 0
d[0x3080:0x30A0] = bytes(0x20)
open(sys.argv[1], "wb").write(d)
PY
  (cd "$w" && "$HACBREWPACK" --keyset "$KEYS" --nspdir nsp --ncadir nca --tempdir temp --backupdir backup \
    --exefsdir exefs --controldir control --noromfs --nologo --titleid "$id" >hbp.log 2>&1) ||
    { grep -iv key "$w/hbp.log" | tail -20 >&2; echo "$game: hacbrewpack failed" >&2; return 1; }
  cp "$w"/nsp/*.nsp "$OUT/$game-4cores.nsp"
  echo "built $OUT/$game-4cores.nsp ($id -> $nro)"
}

pids=()
for game in "${GAMES[@]}"; do
  case "$game" in
    jak1) make_one jak1 0589C457EB868000 sdmc:/switch/jak1/jak1.nro "Jak and Daxter" & ;;
    jak2) make_one jak2 056600FEF1158000 sdmc:/switch/jak2/jak2.nro "Jak II" & ;;
    jak3) make_one jak3 052E968DF048A000 sdmc:/switch/jak3/gk.nro "Jak 3" & ;;
    jakx) make_one jakx 05E1C7A9F0B2A000 sdmc:/switch/jakx/gk.nro "Jak X" & ;;
  esac
  pids+=($!)
done
rc=0
for p in "${pids[@]}"; do wait "$p" || rc=1; done
exit $rc
