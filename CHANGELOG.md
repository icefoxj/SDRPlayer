# Changelog

All notable changes to SP-01 SDR Player. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/);
versions follow [Semantic Versioning](https://semver.org/) (0.x until it has run on hardware).

## [Unreleased]

## [0.1.1] - 2026-12-02

The launcher icon matches the other CardputerZero apps. The receiver is unchanged.

### Changed

- The launcher icon has no light border, like the other CardputerZero apps (ET-01, HM-01). Its alpha comes from the
  icon drawn at 4× on black and on white, so the 45° cuts are smooth and `SP-01` in the band stays opaque (it was
  keyed out with the background colour).

## [0.1.0] - 2026-12-01

The first release. It was seen working on an M5Stack CardputerZero with an RTL-SDR Blog V4:
- the dongle is detected;
- the app starts from the launcher's menu;
- it receives and plays the radio.

DSP load measured on the device: 45 % of one core for FM stereo + RDS at 1.2 MS/s.

### Added

- The SP-01 SDR Player app for the M5Stack CardputerZero with an RTL-SDR Blog V4, in the launcher menu as
  **SDR Player** (`.deb`: binary, launcher entry, icon, udev rule, DVB driver blacklist).
- Receiver from 500 kHz to 1766 MHz:
  - WFM with stereo (pilot PLL) and RDS (station name, radio text, programme type, clock);
  - NFM, AM, USB, LSB and CW with selectable bandwidths;
  - squelch on the channel's SNR; 75 / 50 µs de-emphasis.
- Band scope and waterfall with zoom ×1 – ×8. The VFO moves in software and the dongle is retuned only at the band's edge.
- The V4's features:
  - HF through its upconverter (shown on the info line), the triplexer input and the notch state;
  - sample rates 0.96 – 2.4 MS/s;
  - the R828D's 29 gains or AGC, the RTL2832U AGC, PPM correction;
  - the bias tee (red-orange `BIAS` tag; always off at start and at exit).
- Band plan (25 bands, MW to ADS-B), 50 memories, typed frequencies (MHz / kHz), tuning steps down to 10 Hz (8.33 kHz exact).
- Scanner:
  - a band in chunks, judged from the spectrum, with a whole-band scope;
  - or the memories;
  - hold on signal, skip, lock out, pause.
- ADS-B on 1090 MHz:
  - CRC with one-bit correction, call sign, altitude, position (global and local CPR), speed, track, vertical rate;
  - a radar with distance and bearing from the receiver's position, and a list page.
- rtl_tcp server for SDR++ / SDR# / GQRX over Wi-Fi (all osmocom commands, bias tee included).
- WAV recording of the audio.
- `--demo` (synthetic band, no dongle), `--info`, `--probe` (headless receiver figures over SSH), `--selftest`
  (DSP chain and its CPU load).
- 40 host tests, closed loop on synthetic signals. Screen previews rendered by the app's own code.

[Unreleased]: https://github.com/icefoxj/SDRPlayer/compare/v0.1.1...HEAD
[0.1.1]: https://github.com/icefoxj/SDRPlayer/compare/v0.1.0...v0.1.1
[0.1.0]: https://github.com/icefoxj/SDRPlayer/releases/tag/v0.1.0
