# SDRPlayer — SP-01

A software-defined radio for the **M5Stack CardputerZero** with an **RTL-SDR Blog V4** in its USB-A port. It is an
app in the CardputerZero's launcher menu (**SDR Player**). It covers the whole range of the V4, from 500 kHz to
1766 MHz:

- **Broadcast FM** in stereo, with the station's name and radio text (RDS).
- **NFM, AM, USB, LSB and CW**, from shortwave and ham HF (through the V4's own upconverter) to the airband, marine, 2 m and 70 cm.
- A **band scope and waterfall**, a band plan, 50 memories and a **scanner**.
- **ADS-B** aircraft on 1090 MHz, on a radar.
- An **rtl_tcp server**, so SDR++, SDR# or GQRX on a PC can use the dongle over Wi-Fi.
- WAV recording.

Everything is drawn in the house mech livery.

![SP-01 on a CardputerZero with an RTL-SDR Blog V4 (drawn mock-up; the screen is the app's real frame)](docs/img/hero.png)

> **Status: v0.1.1, running on a CardputerZero with an RTL-SDR Blog V4.**
> - 40 host tests pass. Most are closed loop: synthetic stations go through the real receiver.
>   - FM stereo separation is above 25 dB.
>   - RDS name and text are decoded.
>   - SSB rejects the other sideband by more than 30 dB.
>   - The squelch sits at 0 dB SNR on noise.
>   - The ADS-B decoder matches the reference messages of *The 1090 MHz Riddle*.
>   - The scanner stops on a synthetic airband station.
> - On a CardputerZero, the `.deb` installs and the app starts from the launcher's menu. With the dongle plugged in, the app receives and plays the radio. The arm64 binary also passes `sp01 --selftest` there and under qemu.
> - DSP load measured on the CardputerZero: 45 % of one core for FM stereo + RDS at 1.2 MS/s, 21 – 23 % for the other modes (4 % and 2 % on the development PC). The running app takes 57 % of one core of the four.
> - Every screen image here is drawn by the app's own code from a synthetic band.
> - What still needs the device is listed in [docs/design.md › Check on hardware](docs/design.md#check-on-hardware).

## Screens

| Broadcast FM (stereo, RDS) | Airband AM, squelch, zoom ×2 | 40 m LSB through the upconverter |
|---|---|---|
| ![FM](docs/img/screen-radio-fm.png) | ![Airband](docs/img/screen-radio-air.png) | ![HF](docs/img/screen-radio-hf.png) |

**The radio screen**, top to bottom:

- **Title band:** the unit code, the screen's name, then the battery, the clock, `REC`, a red-orange `BIAS` while the bias tee is on, and `MUTE`.
- **Frequency:** in MHz with one decimal point; the last three digits (the Hz) come after a gap, in grey: `100.100 000 MHZ` is 100.1 MHz. The yellow underline marks the digit the tuning step changes.
- **Right of the frequency:**
  - the **mode** chip;
  - **ST** (stereo pilot locked) and **RDS** (RDS in sync) for FM, or **OPEN** / **SQL** for the squelch in the other modes;
  - the **signal meter**: the channel's SNR in dB (0 – 45), yellow from about 20 dB.
- **Info line:** the station's RDS name and scrolling radio text. Without RDS: the band, the V4's input in use (`HF UPCONV`, `VHF`, `UHF`) and `NOTCH` when the driver has the V4's notch filters on.
- **Band scope:** the spectrum with a 10 dB grid and frequency labels.
  - The VFO is a yellow marker with its filter's width shaded.
  - The squelch level is a dashed red-orange line.
- **Waterfall:** about three seconds of history in graphite, steel and yellow.
- **Tiles:** VOL, SQL, GAIN, STEP, BW and ZOOM. Tab picks one (outlined in yellow), F / X change it.

| Scanner (holding on a hit) | ADS-B radar | rtl_tcp server |
|---|---|---|
| ![Scan](docs/img/screen-scan.png) | ![ADS-B](docs/img/screen-adsb.png) | ![Server](docs/img/screen-server.png) |

| Menu | Bands | Memories |
|---|---|---|
| ![Menu](docs/img/screen-menu.png) | ![Bands](docs/img/screen-bands.png) | ![Memories](docs/img/screen-memories.png) |

| Typing a frequency | Setup | No dongle |
|---|---|---|
| ![Entry](docs/img/screen-entry.png) | ![Setup](docs/img/screen-setup.png) | ![No dongle](docs/img/screen-nodongle.png) |

All screens are on [one sheet](docs/img/screens.png), with the ADS-B list page, the help and the boot card.

## Keys

The CardputerZero's arrows are fn + F / X / Z / C. SP-01 also takes the plain letters as arrows, as the launcher's own screens do.

| Key | Radio screen |
|---|---|
| Z / C (←/→) | tune down / up by the step (hold to keep going) |
| F / X (↑/↓) | change the selected tile (volume, squelch, gain, step, bandwidth, zoom) |
| Tab / Shift+Tab | select the next / previous tile |
| 0–9 and `.` | type a frequency: Enter = MHz, K = kHz (a plain number above 1766 is kHz: `7055`) |
| Enter | menu |
| M | next mode: WFM, NFM, AM, USB, LSB, CW |
| B | bands |
| S / L | save a memory / the memories (D deletes) |
| N | scanner |
| A | ADS-B |
| T | rtl_tcp server |
| R | record audio (again: stop) |
| P | setup |
| Space | mute |
| - / = | volume |
| V Q G W | select the volume, squelch, gain or bandwidth tile |
| H | help |
| ESC | close what is open; on the radio screen, back to the launcher |

Holding ESC makes the launcher end any app: SP-01 then closes the dongle (bias tee off) and saves its settings.

## What you need

| Part | Notes |
|---|---|
| M5Stack CardputerZero | its **USB switch on HOST** (left side): only then is the USB-A port live |
| RTL-SDR Blog V4 | in the USB-A port. The V4 draws about 270 mA; a short USB extension keeps it from levering the port |
| An antenna | the V4 kit's dipole for VHF/UHF; a long wire for MW / shortwave / HF |
| Headphones (optional) | the 3.5 mm jack; the codec moves the sound there when they are plugged in |

## Install

1. Get `sp01-sdr-player_<ver>_arm64.deb`:
   - from the [releases](https://github.com/icefoxj/SDRPlayer/releases) page;
   - or from a CI run's artifacts (Actions › Build › *SDRPlayer-cardputerzero*);
   - or build it yourself (see [Build](#build)).
2. Copy it to the CardputerZero and install it:

   ```bash
   scp sp01-sdr-player_<ver>_arm64.deb <user>@<cardputerzero>:/tmp/
   ssh <user>@<cardputerzero> sudo dpkg -i /tmp/sp01-sdr-player_<ver>_arm64.deb
   ```

3. **SDR Player** shows up in the launcher menu.

What the package installs:

- the app in `/usr/share/APPLaunch/bin/sp01`, with its launcher entry and icon;
- a udev rule so the launcher's user can open the dongle (`/etc/udev/rules.d/60-sp01-rtlsdr.rules`);
- a blacklist for the DVB-T TV driver that would otherwise claim the dongle (`/etc/modprobe.d/sp01-blacklist-dvb.conf`). The install also unloads that driver if it is loaded.

The RTL-SDR Blog driver (the librtlsdr fork that knows the V4) and libusb are built into the binary, so nothing else is needed.

Over SSH:

- `sp01 --info` lists the screen, keyboard, sound card and dongles it finds.
- `sp01 --probe 10 --freq 100.1 --mode WFM` runs the receiver without the screen and prints power, SNR, stereo and RDS once a second.
- `sp01 --selftest` checks the DSP chain and prints its CPU load.
- `sp01 --demo` runs the whole app on a synthetic band, with no dongle.

## Using it

### Modes and bands

**B** opens the band plan. Choosing a band sets its mode, step and bandwidth:

| Bands | Mode |
|---|---|
| MW AM (530 – 1710 kHz) | AM |
| Shortwave broadcast: 49, 41, 31, 25, 19, 16 and 13 m | AM |
| Ham 80 m and 40 m | LSB |
| Ham 20 m, 15 m and 10 m | USB |
| CB 11 m | AM |
| FM broadcast (87.5 – 108 MHz) and extended FM (76 – 87.5 MHz) | WFM |
| Airband (118 – 137 MHz) | AM |
| Ham 2 m | NFM |
| Marine VHF | NFM |
| NOAA weather | NFM |
| Ham 70 cm | NFM |
| ISM 433 | NFM |
| PMR446 | NFM |
| FRS / GMRS | NFM |
| ADS-B 1090 MHz | opens the radar |

Broadcast FM's de-emphasis is 75 µs, as in Brazil and the Americas. Europe uses 50 µs: SETUP › FM DE-EMPHASIS.

### The V4's features

- **HF:** below 28.8 MHz the V4 switches to its built-in upconverter. The driver handles the offset, so you tune the real frequency. HF wants a long wire antenna, and strong broadcast signals may still need attenuation.
- **Bias tee:** SETUP › BIAS TEE puts **4.5 V** (up to 180 mA) on the antenna connector, for an active antenna or an LNA.
  - It always starts off, and SP-01 switches it off when it exits.
  - Never turn it on with a DC-shorted antenna or a plain receiver input on the line.
- **Gain:** AUTO uses the R828D's AGC; the GAIN tile steps through the dongle's 29 gains (0 – 49.6 dB). SETUP › RTL AGC switches the RTL2832U's digital AGC.
- **PPM:** the V4 has a 1 PPM TCXO, so the correction is 0 by default.
- **Sample rate:** SETUP › SAMPLE RATE, from 0.96 to 2.4 MS/s.
  - The band scope shows 90 % of it.
  - The default 1.2 MS/s keeps the CPU load down.

### Scanner

**N** scans the band you are in. The scope shows the whole band as the scanner sweeps it, a chunk at a time.

- It stops on the first channel above the squelch: SQL, or 10 dB when SQL is off. F / X change the threshold.
- It moves on after 2.5 s of silence.
- Keys while scanning:

  | Key | Action |
  |---|---|
  | C | skip |
  | L | lock out the channel (U clears the lockouts) |
  | Space | pause |
  | Enter | listen: back to the radio on that channel |
  | Z | restart from the bottom of the band |
  | B | scan another band |
  | M | scan the memories instead |

### ADS-B

**A** tunes 1090 MHz at 2 MS/s with full gain and decodes Mode S / ADS-B.

- Set the receiver's position in SETUP (RX LATITUDE / LONGITUDE) to see the aircraft on the radar, with distance and bearing.
- F / X zoom the radar: 10 – 200 NM.
- Tab switches to a full list with ICAO address, flight, altitude, speed, track, vertical rate, distance and age.

### rtl_tcp server

**T** starts an rtl_tcp server on port 1234 (SETUP › RTL-TCP PORT). In SDR++, SDR#, GQRX or SDRangel, choose the
**RTL-TCP** source with the address shown on the screen.

- The client tunes the dongle, sets the rate, the gain, the bias tee…; SP-01 shows what it sends and a band scope of it.
- At 2.4 MS/s that is 4.8 MB/s. Over the CardputerZero's 2.4 GHz Wi-Fi, 1.2 – 1.92 MS/s may be steadier.
- Like rtl_tcp itself it has **no password**: use it on a network you trust.
- ESC stops it.

### Recording

**R** records what you hear to `~/sp01/recordings/YYYYMMDD-HHMMSS_<MHz>MHz_<MODE>.wav` (48 kHz stereo). Press R again to stop.

## Build

```bash
# Tests (any C++14 compiler, MinGW gcc 6.3 included)
g++ -std=c++14 -O2 -Icore/src core/src/*.cpp core/test/*.cpp -o tests && ./tests

# The CardputerZero app and its .deb (Linux or WSL: g++-aarch64-linux-gnu make curl bzip2 dpkg-dev)
cardputerzero/build.sh                 # -> cardputerzero/build/sp01, cardputerzero/build/sp01-sdr-player_<ver>_arm64.deb
CXX=g++ cardputerzero/build.sh         # a host build: cardputerzero/build/host/sp01 --selftest

# The screen images in docs/img (g++ and Pillow)
python tools/previews.py
```

`build.sh` downloads libusb 1.0.30 and the RTL-SDR Blog driver at a pinned commit, checks their SHA-256 and links them
in statically.

## How it works

- **Signal path:** IQ from the dongle → software VFO → decimation in stages → per mode:
  - **WFM:** discriminator, pilot PLL, stereo matrix, RDS from the pilot's third harmonic.
  - **NFM / AM:** a 48 kHz channel filter.
  - **SSB / CW:** a sharp 12 kHz channel filter and an AGC.
- **Spectrum:** an 8192-point FFT feeds the scope and the SNR that drives the squelch and the scanner.
- **Retuning:** the dongle is retuned only when the channel nears the edge of its band.

All of it is described, with every filter, in [docs/design.md](docs/design.md).

```
core/src/           portable C++14, tested on the PC:
    dsp.*             FIR design (Kaiser), decimators, NCO, filters, fast atan2
    fft.*             FFT, spectrum frames, noise floor, channel SNR
    receiver.*        WFM (stereo), NFM, AM, USB, LSB, CW, squelch
    rds.*             RDS demodulator and decoder
    adsb.*            Mode S demodulator, CRC, CPR, aircraft table
    engine.*          the DSP thread's work
    app.*             screens, keys, tuning, scanner, memories, waterfall
    ui.*, gfx.*, mechfont.*   the mech screens (vector drawing, stroke font)
    bands.*, settings.*, rtltcp.*, synth.*
core/test/          the tests
cardputerzero/      the Linux app: framebuffer, keyboard, librtlsdr, aplay, rtl_tcp server, main loop;
                    build.sh and packaging/ (.desktop, icon, udev rule, blacklist, postinst)
tools/              preview.cpp and previews.py: the screens as PNGs
docs/               design.md, img/
```

## License

SP-01's source code is MIT licensed ([LICENSE](LICENSE)).

The `sp01` binary in the .deb links librtlsdr (RTL-SDR Blog fork, GPL-2.0-or-later) and libusb (LGPL-2.1-or-later)
statically, so the binary as a whole is distributed under the GPL-2.0-or-later. Those libraries' sources are the ones
`cardputerzero/build.sh` names.

The vector font and the drawing code come from the family's
[CrealityHiMonitor](https://github.com/icefoxj/CrealityHiMonitor) (HM-01).
