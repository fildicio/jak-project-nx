# Jak Project Switch

> ⚠️ **Disclaimer: Unofficial, non-commercial fan project.**  
> This is an unofficial Nintendo Switch port of the [OpenGOAL project](https://github.com/open-goal/jak-project). It is **not** affiliated with, endorsed by, or sponsored by the OpenGOAL team, Naughty Dog, Sony Interactive Entertainment, or Nintendo.

OpenGOAL decompiles and recompiles the original *Jak and Daxter* trilogy (*Jak 1* → *Jak 3*) to run natively using GOAL, a custom LISP language developed by Naughty Dog. 

This repository adapts that work to run on the Nintendo Switch, replacing the upstream OpenGL rendering pipeline with a custom low-level **deko3D** rendering backend target for optimal 60 FPS hardware performance.

---

## Technical Architecture & Rendering

- **Engine Core:** Powered by the OpenGOAL C++ runtime (`gk`) executing compiled GOAL bytecode natively on ARM64 (`aarch64`).
- **Graphics Pipeline:** Translated from desktop OpenGL to Horizon OS native **deko3D** API for low overhead and locked frame rates.
- **Platform Tooling:** Built using the [devkitPro / libnx](https://github.com/switchbrew/libnx) homebrew toolchain.

---

## Attribution & Licensing

- **Acknowledgments:** Special thanks to **Pokeko** — this port wouldn't be possible without their invaluable help and contributions.
- The overwhelming majority of this codebase originates from [open-goal/jak-project](https://github.com/open-goal/jak-project), licensed under the **ISC License** — see [LICENSE](LICENSE).
- The code written for this port by Filippo di Ciocchis (fildicio) may not be reused, shared or sold without permission — see [LICENSE-PORT](LICENSE-PORT); [LICENSING.md](LICENSING.md) lists which files.
- Full attribution for OpenGOAL, devkitPro/libnx, and other third-party libraries can be found in [CREDITS.md](CREDITS.md).

### Support & Donations

- If you would like to support the ongoing development of this Nintendo Switch port, you can do so here: **https://www.paypal.com/paypalme/fildicio**
- Please also consider supporting the upstream decompilation work directly through the [OpenGOAL Project](https://github.com/open-goal/jak-project).

---

## Pre-compiled Binaries & Re-upload Policy

Pre-compiled Switch binaries (`.nro` files) and associated tools (`extractor.exe`, `goalc.exe`) published under [Releases](https://github.com/fildicio/jak-project-switch/releases) are maintained and published by **fildicio**.

- **Re-uploading or mirroring binaries:** Re-uploading, mirroring, or redistributing pre-compiled binaries (`.nro`, `extractor.exe`, `goalc.exe`) is **strictly prohibited without explicit attribution to fildicio** and a direct link to the [official repository](https://github.com/fildicio/jak-project-switch).
- **Official Build Verification:** Official binary releases render a compiled-in **"made by fildicio"** credit splash during the boot sequence and output the same marker in `gk_boot_log.txt`. 
- **Building from Source:** You are free to compile the project from source yourself for your own personal use.

---

## Asset Distribution Notice

This repository contains **NO copyrighted game assets**, ROMs, ISOs, textures, audio, or game data from any *Jak and Daxter* title. 

Users must supply and extract their own game assets from legally purchased original PS2 retail discs. *Jak and Daxter* and all related trademarks are the property of Sony Interactive Entertainment and Naughty Dog. Nintendo Switch is a registered trademark of Nintendo Co., Ltd.

---

## Takedown Requests

If you are a rights holder and believe that content in this repository infringes upon your copyright or trademark, please open an issue or contact the repository maintainer directly to resolve the matter promptly.

---

## Setup & Asset Extraction Guide

### Prerequisites

1. **Windows PC** with [MSYS2](https://www.msys2.org/) installed.
2. **Legitimate PS2 ISO files:** `jak1.iso`, `jak2.iso`, and/or `jak3.iso`.
3. **Release Files:** Download the latest assets from the [Releases Page](https://github.com/fildicio/jak-project-switch/releases):
   - NRO Executables: `jak1.nro`, `jak2.nro`, `jak3.nro`
   - Tooling Package: `extractor-windows-x86_64.zip` (contains `extractor.exe` and `goalc.exe`)

---

### Step 1: Directory Setup

1. Download and extract the `jak-project-switch-main` repository source archive.
2. Extract `extractor.exe` and `goalc.exe` directly into the root folder of `jak-project-switch-main`.
3. Move your PS2 game ISO files (`jak1.iso`, `jak2.iso`, `jak3.iso`) into the root directory.

---

### Step 2: Asset Extraction & ARM64 Compilation

Open **PowerShell** or **CMD** in your project root folder and run `extractor.exe` targeting ARM64 for each game you own:

```powershell
# For Jak 1
.\extractor.exe ".\jak1.iso" --extract --decompile --compile --game jak1 --instruction-set arm64 --proj-path "."

# For Jak II
.\extractor.exe ".\jak2.iso" --extract --decompile --compile --game jak2 --instruction-set arm64 --proj-path "."

# For Jak 3
.\extractor.exe ".\jak3.iso" --extract --decompile --compile --game jak3 --instruction-set arm64 --proj-path "."
```

---

### Step 3: Copy the Game to the SD Card

In the project root folder, in **MSYS2** (or a macOS/Linux terminal), for each game you own. Example for Jak 1:

```bash
mkdir -p build-switch/game
cp jak1.nro build-switch/game/gk.nro        # the NRO from the Releases page
GAME=jak1 ./scripts/package-switch.sh build-switch iso_data/jak1 build-switch/sd-card
```

For the other games, use `jak2.nro` with `GAME=jak2` and `iso_data/jak2`, or `jak3.nro` with `GAME=jak3` and `iso_data/jak3`. Then copy the `switch` folder from `build-switch/sd-card/` to the root of your SD card.

**Updating:** replace only the `.nro` file. Your saves are in `sdmc:/switch/jakN/OpenGOAL/`, so do not delete the game folder.

You can now start the game from hbmenu with full memory (hold **R** while opening any installed game). For a home-screen icon and the 4th CPU core, continue with Step 4.

---

### Jak X: Combat Racing (Beta)

Jak X lives in the `jakx-port` branch: use the source archive of the Jak X release (not the one for Jak 1-3) for Step 1, and the USA v2.00 disc. The steps are the same:

```bash
# Step 2 (Windows: .\extractor.exe, same options)
./extractor "./jakx.iso" --extract --decompile --compile --game jakx --instruction-set arm64 --proj-path "."
# Step 3
mkdir -p build-switch-jakx/game && cp jakx.nro build-switch-jakx/game/gk.nro
GAME=jakx ./scripts/package-switch.sh build-switch-jakx iso_data/jakx build-switch-jakx/sd-card
```

It needs about 6 GB on the SD card, in `sdmc:/switch/jakx/`. The home-screen icon of Step 4 is made with `scripts/switch/make_forwarder_nsp.sh nsp jakx` (title ID `05E1C7A9F0B2A000`) and starts `sdmc:/switch/jakx/gk.nro`. Online play is not available.

---

### Step 4 (optional): Home-Screen Icons (NSP) with the 4th CPU Core

The NSP is only a small launcher: it starts the `.nro` on your SD card. It contains no game data and no keys, and game updates do not need a new NSP. Games started this way may use the 4th CPU core, which the port uses to load areas in the background. A game started from hbmenu can only use that core if the title you opened allows it.

**You need:**

- macOS, Linux or Windows with WSL2, with `git`, `make`, a C compiler, `python3` and [Docker](https://www.docker.com/) running.
- A `prod.keys` file dumped from **your own console**. Never share it, and never add it to an issue.
- A Switch with custom firmware that can install homebrew NSPs.

**1. Name the game files as the launchers expect them:**

| Game | File on the SD card | Title ID |
|---|---|---|
| Jak 1 | `sdmc:/switch/jak1/jak1.nro` | `0589C457EB868000` |
| Jak II | `sdmc:/switch/jak2/jak2.nro` | `056600FEF1158000` |
| Jak 3 | `sdmc:/switch/jak3/gk.nro` | `052E968DF048A000` |

After Step 3 every game is called `gk.nro`: rename it for Jak 1 and Jak II, and leave it for Jak 3.

**2. Build the packing tool** (in any folder):

```bash
git clone https://github.com/rlaphoenix/hacBrewPack.git
cd hacBrewPack
cp config.mk.template config.mk
make
```

**3. Build the three launchers** (in the project root folder, with your own paths):

```bash
KEYS="$HOME/.switch/prod.keys" \
HACBREWPACK="/path/to/hacBrewPack/hacbrewpack" \
bash scripts/switch/make_forwarder_nsp.sh
```

This writes `nsp/jak1-4cores.nsp`, `nsp/jak2-4cores.nsp` and `nsp/jak3-4cores.nsp`. The keys file is only read, never copied. The home-screen pictures are `game/switch/gk-cover-jak1.jpg`, `gk-cover-jak2.jpg` and `gk-cover-jak3.jpg` (256 x 256 JPEG).

**4. Install** the `.nsp` files with your usual title installer. If you have older Jak icons, delete those icons first (not the `switch/jakN` folders) and restart the console.

**5. Check the 4th core:** play for a minute, then look in `sdmc:/switch/jakN/gk_run_log.txt`. `process core mask = 0xf` means the game may use all four cores; `0x7` means only three.

**If an icon opens and closes at once:** check the file name in the table above, then read `launcher_log.txt` in the same folder. It shows where the start stopped.
