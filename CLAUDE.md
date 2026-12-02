# CLAUDE.md

Guidance for Claude Code when working in this repository.

## The project

SDRPlayer (unit code **SP-01**) is a software-defined radio app for the **M5Stack CardputerZero** (Linux on a
Raspberry Pi CM0, 320 × 170 screen, keyboard) with an **RTL-SDR Blog V4** dongle in its USB-A port. It is an app in
the CardputerZero's launcher menu, built the same way as CrealityHiMonitor's CardputerZero app (HM-01).

- A portable core in `core/src` (C++14, no OS headers) does the DSP, the decoders, the app's behaviour and the
  drawing. It is tested on the PC (`core/test`), and `tools/preview.cpp` renders its screens.
- `cardputerzero/` is the Linux layer: framebuffer, keyboard, librtlsdr (the RTL-SDR Blog fork, linked statically),
  aplay, the rtl_tcp server and the main loop. `build.sh` cross-compiles it and makes the `.deb`.

Public repository: https://github.com/icefoxj/SDRPlayer (branch `main`). The user asked for it to be public
(2026-12-01).

## Language

**All project material is in English:** docs, code, comments, identifiers, file names, commit messages and the text on
the screens. The user talks in Brazilian Portuguese; answer in Portuguese, but keep everything committed in English.

## User requirements (do not break without asking)

From the original request (2026-12-01): "Vamos criar um app para rodar no cardputer zero, da mesma maneira que fizemos
com o CrealityHiMonitor. Esse programa vai chamar SDRPlayer e vai usar um dongle RTL-SDR v4 ligado na USB do cardputer
zero. Quero visual mech, como os outros app e deve ser colocado no menu do cardputer zero. Veja as funcionalidades que
estão disponiveis no rtl-sdr v4 para criar elas no app. Crie readme.md, claude.md e publique no github, no repositório
SDRPlayer, publico."

1. **A CardputerZero app like HM-01's:**
   - It is a Linux binary: a `.desktop` entry in `/usr/share/APPLaunch/applications` puts it in the launcher's menu.
   - ESC returns to the menu. Static binary, `.deb` package.
2. **Named SDRPlayer**, using an **RTL-SDR Blog V4** on the CardputerZero's USB port.
3. **Mech look like the other apps:**
   - graphite / grey / yellow #FFCC00 (never orange), red-orange #FF5533 for warnings;
   - the unit code knocked out of a title band with hazard stripes;
   - 45° cuts and the chamfered stroke font.
4. **In the CardputerZero's menu:** the launcher entry is **SDR Player**.
5. **The V4's features in the app:**
   - the 500 kHz – 1766 MHz range, HF through its upconverter, the sample rates;
   - its gains and the RTL AGC, PPM, the bias tee;
   - the triplexer / notch information.
   - On top of that, the classic RTL-SDR uses: broadcast FM with stereo and RDS, NFM/AM/SSB/CW, band scope and waterfall, scanner, ADS-B, rtl_tcp, recording.
6. **README.md and CLAUDE.md, public GitHub repo `SDRPlayer`.**

This is an app, not a kit: no CAD, website page or cost workbook (HM-01 has none either). Ask before adding them.

## Current phase: v0.1.1 released, running on the user's CardputerZero

- 40 host tests pass (`core/test`), most closed loop on synthetic signals.
- The arm64 `.deb` builds in WSL, and the arm64 binary passes `--selftest` under qemu-user.
- Screens are rendered by `tools/previews.py` and checked by eye.
- **Installed on the user's CardputerZero (2026-12-01)** with `dpkg -i` over SSH:
  - `--info` found the framebuffer (320 × 170, RGB565, stride 640), the keyboard and the ES8389 card for `aplay`.
  - `--selftest` passed there: stereo, RDS and ADS-B decode.
- **With the RTL-SDR Blog V4 plugged in (2026-12-01):**
  - The dongle enumerated through the hub ("RTLSDRBlog Blog V4", high speed) with no power errors in `dmesg`.
  - The DVB driver stayed unloaded, and the udev rule gave the device node mode 0666.
  - The user opened **SDR Player** from the launcher's menu. The app streamed, `aplay` played on the ES8389, and the screen grabbed from `/dev/fb0` showed the live scope.
  - Then the user tuned the radio and confirmed: **"Tudo funcionando"** ("everything works").
  - What is still open is listed in `docs/design.md` › "Check on hardware".
- **CPU measured on the device:**
  - `sp01 --selftest` (Cortex-A53 at 1 GHz, `ondemand` governor at its maximum): 44.6 % of one core for WFM stereo + RDS + spectrum at 1.2 MS/s, 21 – 23 % for the other modes. That is about 11 times the development PC's figure (Ryzen 9 5950X: 4.0 % and ~2 %).
  - The running app (WFM, 1.2 MS/s, all threads, `ps`): 57 % of one core. The CPU as a whole was 82 % idle, at 53.7 °C, not throttled.
- **v0.1.0 released (2026-12-01):** tag `v0.1.0`; `release.yml` attaches the `.deb`.
- **v0.1.1 released (2026-12-02):** the launcher icon without the light border, as ET-01 and HM-01 (tag `v0.1.1`).
- Another RTL-SDR app is installed on the user's device: `rtl-sdr-receiver` 0.1.5 ("RTL SDR" in the menu, with Debian's `librtlsdr0` and its own `99-rtl-sdr-receiver.rules`). Only one program can open the dongle at a time.
- The CardputerZero (from HM-01's notes, 2026-11-23):
  - It reaches the network over Wi-Fi only; installing is `dpkg -i` over SSH.
  - The SSH password is used for the session only (`sshpass` in WSL) and stored nowhere.
  - Another Raspberry Pi on the LAN answers SSH with the same login and is not the CardputerZero: check for `/usr/share/APPLaunch` and a 320 × 170 `/dev/fb0` before installing.

## Commands

```bash
# Tests (WSL g++ is fast; MinGW gcc 6.3 on Windows also builds them: keep core/ C++14)
g++ -std=c++14 -O2 -Wall -Wextra -Icore/src core/src/*.cpp core/test/*.cpp -o build/tests && ./build/tests [filter]

# The CardputerZero app + .deb (WSL Ubuntu-24.04 as root: g++-aarch64-linux-gnu, make, curl, bzip2, dpkg-dev)
wsl -d Ubuntu-24.04 -u root -- bash -lc "cd /mnt/e/GitHub/SDRPlayer && bash cardputerzero/build.sh"
#   CXX=g++ ... build.sh          host build: cardputerzero/build/host/sp01 --selftest
#   qemu-aarch64-static cardputerzero/build/sp01 --selftest      the arm64 binary (qemu-user-static is installed)

# Screens -> docs/img and the launcher icon (g++ + Pillow; Pillow is in the FilamentRecycler venv)
/e/GitHub/FilamentRecycler/.venv/Scripts/python tools/previews.py      # ~2 min with MinGW (compile time)

# On the device (over SSH)
sp01 --info | --selftest | --probe 10 --freq 100.1 --mode WFM | --demo
```

- After any change to `ui.*`, `gfx.*`, `mechfont.*` or what the app shows, run `tools/previews.py` and commit the
  regenerated `docs/img/` and `cardputerzero/packaging/sp01_100.png` with the code.
- Look at the result before committing: read `docs/img/screens.png` and `docs/img/hero.png`. The Read tool may serve a
  cached image for a path it read before: copy the file to a new name to check it.

## Layout

```
core/src/       dsp (FIR design, decimators, NCO, filters, fastAtan2), fft (spectrum, floor, channelSnr),
                receiver (modes, stereo, squelch), rds, adsb, engine (the DSP thread's work), app (screens, keys,
                tuning, scanner, memories, waterfall), ui + gfx + mechfont (drawing), bands (V4 range, band plan,
                steps, frequency text), settings (config file, WAV header), rtltcp (protocol), synth (test signals,
                --demo), version.h
core/test/      check.h (runner), test_dsp, test_adsb, test_app, test_misc, util.h
cardputerzero/  src/main.cpp (threads, loop, --info/--probe/--selftest), sdr.* (librtlsdr, IQ ring), audio.*
                (aplay, drift, WAV), server.* (rtl_tcp), platform.* (framebuffer, keyboard, system, config);
                build.sh; packaging/ (control, .desktop, icon, udev rule, DVB blacklist, postinst, copyright)
tools/          preview.cpp (renders every screen from a synthetic band), previews.py (PNGs, sheet, hero, icon)
docs/           design.md (the contract), img/ (generated)
```

## Design rules

- **The mech look:**
  - straight lines and 45° cuts;
  - a title band with `SP-01` knocked out and hazard stripes;
  - panels with cut corners and an accent tick;
  - brackets and speed dashes.
  - Text is the stroke font only, upper case (`fitText` maps the rest).
- **Colours (`ui.h` `pal`):**
  - graphite `bezel` / `face`, `dim`, `mid`, `grey` #A7ABB1, `text`;
  - **yellow #FFCC00** for accents, never orange;
  - **red-orange #FF5533** for warnings (bias tee on, recording, no dongle, errors);
  - text drawn on yellow is dark (`bezel`).
- **Smallest text is cap 7 with a 1 px stroke** (`kTiny`, `kLab`): each font grid line falls on a whole pixel. At cap 6 the 8 closed into a block and 6 read as G (seen 2026-12-01). Do not go smaller.
- **Layout (320 × 170), the radio screen:**
  - title band 2–19 and rule at 23.5;
  - frequency baseline 49 (cap 20); mode chip, tags and meter at x 226–316;
  - info line at 64; scope 67–101; waterfall 102–145 (`kWaterfallRows` = 44); tiles 147–169.
- **Drawing:**
  - vector shapes through `Canvas`;
  - the scope's fill, the waterfall and tints are direct pixel writes (fast);
  - a full frame is redrawn on news (key, spectrum frame) and 4 times a second otherwise.
- **DSP:**
  - Kaiser filters at 60 dB;
  - decimation in stages, largest factor first;
  - audio is always 48 kHz (rates are multiples of 240 kHz).
  - The pilot phase of the current sample feeds every reference (see design.md › Stereo).
- **Tuning:**
  - The VFO moves in software.
  - The dongle is retuned only at the band's edge or near DC in the narrow modes, and then lands a quarter band away (design.md › Tuning).
  - Every retune bumps `gen`; spectrum frames from an older `gen` are dropped.
- **Bias tee: always off at start and at exit** (`Sdr::close`), never saved. It puts 4.5 V on the antenna port.
- **Keys:**
  - F / X / Z / C are arrows, as on the launcher's own screens, so they cannot be letter shortcuts (`U` clears lockouts because `C` is right).
  - The keyboard is never grabbed: the launcher reads ESC (hold = end the app).

## Keep in sync

- **Version:**
  - `core/src/version.h` (build.sh and the previews read it);
  - the README status line;
  - `CHANGELOG.md`;
  - the release notes.
- **Keys:**
  - `App::key*` in `app.cpp`;
  - `Keyboard::poll` in `platform.cpp`;
  - the help overlay in `ui.cpp`;
  - the README keys table and the scanner key table;
  - `usage()` in `main.cpp`.
- **Band plan:** `bands.cpp` `kBands` ↔ the README band list ↔ the test `band_lookup`.
- **V4 facts:** `pathOf` / `notchOn` (`bands.cpp`) mirror the driver's `tuner_r82xx.c` limits (≤ 2.2, 85–112, 172–242 MHz; HF ≤ 28.8 MHz, VHF < 250 MHz). Check them when the pinned driver commit changes.
- **Dependencies:** `build.sh` pins `LIBUSB_VER` / `RTLSDR_COMMIT` and their SHA-256 ↔ the README build section ↔ `packaging/copyright`.
- **Settings keys:** `settings.cpp` ↔ the parameter table in `docs/design.md` §11.
- **DSP numbers:** the tables in `docs/design.md` §3 follow `receiver.cpp`, `defaultBandwidth` and `bandwidthChoices`.
- **Packaging:** `.desktop` / icon / udev / blacklist paths ↔ `build.sh` ↔ the README install section.
- Record user-visible changes in `CHANGELOG.md` under `[Unreleased]`.

## Releases

- Annotated tags `vMAJOR.MINOR.PATCH` on `main`. Stay on 0.x until it has run on hardware.
- **Before tagging:**
  - CI green;
  - the `CHANGELOG.md` section written;
  - the version bumped everywhere above.
- Pushing the tag runs `release.yml`: it reruns the build workflow and publishes the `.deb`, with the tag's CHANGELOG section as the notes.
- Commit and push only when the user asks; push straight to `main`.

## Gotchas

- **Static build:** `build.sh` links glibc, libusb and librtlsdr statically, so the binary runs on the device's
  Debian whatever its glibc.
  - No libasound: sound goes through `aplay`.
  - Use numeric addresses only: static glibc cannot load NSS for host names.
- **librtlsdr:**
  - Compiled with `rtlsdr_STATIC` (else `RTLSDR_API` means dllimport-style visibility) and `DETACH_KERNEL_DRIVER`.
  - Its own CMake is not used; `build.sh` compiles the six library sources.
  - It prints to stderr ("Found Rafael Micro R828D tuner", "RTL-SDR Blog V4 Detected").
- **WSL:**
  - `dpkg-deb` refuses a staging directory on a Windows drive (777 permissions), and configure is slow there: `build.sh` works in `mktemp -d`.
  - `wsl` prints a `.wslconfig` warning on every call; filter it out.
- **GitHub archive tarballs** have changed checksums before (2023). If `build.sh` reports a mismatch for the
  rtl-sdr-blog archive, check the commit and update `RTLSDR_SHA` deliberately; never remove the check.
- **The launcher:**
  - It keeps reading the keyboard while an app runs; holding ESC sends SIGTERM to the app's process group (aplay included), then SIGKILL.
  - `main.cpp` handles SIGTERM: it closes the dongle (bias tee off) and saves the settings.
- **Audio:**
  - ALSA's default is HDMI on the CardputerZero: `AudioOut::findDevice` takes the first card without "hdmi" (the ES8389).
  - The pipe to aplay is shrunk to 4 KB, or it would hold 340 ms.
- **MinGW 6.3:**
  - no `%lld` in its format checks (frequencies are printed with `%ld` and a `long` cast: they fit 32 bits);
  - no `std::to_string`, no `llabs`.
  - Keep `core/` free of threads and POSIX headers.
- **The Bash tool mangles quotes and `\n`** in heredocs and `sed`. Write patch scripts to a file, or use the Edit tool.
