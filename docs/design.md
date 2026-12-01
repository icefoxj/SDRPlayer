# SP-01 SDR Player: design

The contract for the code in `core/` and `cardputerzero/`. Numbers marked *design* are chosen values, *measured* ones were
measured (and say where), *datasheet* ones come from the vendor. Nothing here has run on the CardputerZero yet: see
[Check on hardware](#check-on-hardware).

## 1. The hardware

### M5Stack CardputerZero

| | |
|---|---|
| SoC | Raspberry Pi CM0 (RP3A0 / BCM2837), 4 × Cortex-A53 at 1 GHz, 512 MB LPDDR2 (M5Stack docs) |
| OS | Debian 13 trixie, aarch64 (seen on the user's unit, CrealityHiMonitor 2026-11-23) |
| Screen | 1.9" ST7789V3, 320 × 170, `/dev/fb0` (panel-mipi-dbi), RGB565, stride 640 (seen on the unit) |
| Keyboard | 46 keys on a TCA8418, evdev; arrows are fn + F / X / Z / C, ESC and Tab are keys of their own (M5Stack docs) |
| Sound | ES8389 codec, AW8737A amplifier and 1 W speaker, 3.5 mm TRRS jack with plug detection: the codec switches to the jack by itself (M5Stack docs). ALSA's default is HDMI; the speaker card has no "hdmi" in its id (seen on the unit) |
| USB | one USB-A host port behind a GL852G hub, live only with the side switch on **Host** (M5Stack docs) |
| Launcher | APPLaunch: `.desktop` files in `/usr/share/APPLaunch/applications`; it runs the app blocking and gives it the framebuffer; holding ESC sends SIGTERM to the app's process group, then SIGKILL (launcher source, `cp0_external_app_runner.cpp`) |

### RTL-SDR Blog V4 (datasheet V1.0, December 2024)

| | |
|---|---|
| Tuner / ADC | Rafael R828D / Realtek RTL2832U, 8 bits |
| Range | 500 kHz – 1.766 GHz |
| Bandwidth | 2.56 MHz stable, up to 3.2 MHz with drops |
| HF | built-in upconverter, 28.8 MHz LO: below 28.8 MHz the driver tunes freq + 28.8 MHz by itself |
| Front end | triplexer HF (≤ 28.8 MHz) / VHF (< 250 MHz) / UHF, plus notch filters for broadcast AM, FM and DAB |
| Reference | 1 PPM TCXO |
| Bias tee | 4.5 V, up to 180 mA, switched in software |
| Current | 250 – 270 mA typical |

The driver (rtlsdrblog/rtl-sdr-blog `tuner_r82xx.c`) switches the notches **off** inside their bands (≤ 2.2 MHz,
85 – 112 MHz, 172 – 242 MHz) and **on** everywhere else, and bypasses the tracking filter on HF. `bands.cpp`
(`pathOf`, `notchOn`) mirrors those limits for the info line.

### What the V4 offers, and where SP-01 uses it

| V4 feature | SP-01 |
|---|---|
| 500 kHz – 1766 MHz | the whole range: typed frequencies are checked against it; the band plan spans MW to ADS-B |
| HF upconverter | MW, shortwave, ham HF in AM / USB / LSB / CW; the info line shows `HF UPCONV` |
| Triplexer, notches | shown on the info line (`HF` / `VHF` / `UHF`, `NOTCH`); the driver switches them |
| 8-bit IQ up to 2.56 MS/s stable | 0.96 / 1.2 / 1.44 / 1.92 / 2.4 MS/s (multiples of 240 kHz, so audio is exactly 48 kHz) |
| R828D gain steps (29, 0 – 49.6 dB) | GAIN tile: AUTO (tuner AGC) or any step the dongle lists |
| RTL2832U digital AGC | SETUP › RTL AGC |
| 1 PPM TCXO | PPM correction in SETUP (0 by default) |
| Bias tee | SETUP › BIAS TEE, a red-orange `BIAS` tag in the title band, always off at start and at exit |
| 1090 MHz reach | ADS-B decoder and radar |
| Raw IQ | rtl_tcp server for PC software |

## 2. Architecture

```
librtlsdr reader thread   USB transfers (15 x 32 KB) -> IqRing (8 MB)                   sdr.cpp
DSP thread                IqRing -> Engine: u8 -> float, DC block, spectrum,
                          receiver (audio) | ADS-B decoder | spectrum only
                          -> AudioOut ring, rtl_tcp queue, snapshot (mutex)               main.cpp, core/engine
audio writer thread       ring -> aplay pipe (paced by the codec)                         audio.cpp
rtl_tcp thread            accept one client, send IQ, apply its commands                  server.cpp
main thread               keys -> App; snapshot -> App; App.request() -> dongle + Engine;
                          ui.cpp draws App's state -> framebuffer                         main.cpp, core/app, core/ui
```

Everything in `core/` is portable C++14 (MinGW gcc 6.3 builds the tests too). `App` holds no hardware: the tests and
`tools/preview.cpp` drive it with a synthetic band (`synth.cpp`) through the real `Engine`.

## 3. The receiver (`receiver.cpp`)

All filters are Kaiser-windowed sincs designed for **60 dB** of stop band (*design*; the 8-bit ADC has ~48 dB), length
≈ 3.6 × rate / transition. Decimation goes in stages (the prime factors, largest first), each stage stopping only what
would fold into the pass band.

| Mode | Chain from the dongle | Channel | Detector | Audio |
|---|---|---|---|---|
| WFM | to 240 kHz, pass ±100 kHz, stop 140 kHz | the chain | FM discriminator (`fastAtan2`), ±75 kHz = ±1 | pilot PLL, stereo matrix, 15 kHz low-pass (stop 18.5 kHz), ÷5, de-emphasis 75 µs (50 µs in SETUP) |
| NFM | to 48 kHz, pass bw/2 + 1.5 kHz | ±bw/2 complex FIR (bw 6.25 / **12.5** / 25 kHz) | FM discriminator, ±5 kHz = ±1 | 3.4 kHz low-pass, two 250 Hz high-passes (CTCSS out) |
| AM | to 48 kHz | ±bw/2 (bw 5 / 8 / **10** kHz) | envelope ÷ carrier (40 ms average) | bw/2 low-pass, 60 Hz high-pass |
| USB / LSB | to 48 kHz, then ÷4 to 12 kHz | 300 Hz … 300 Hz + bw (bw 1.8 / **2.4** / 2.8 / 3 kHz), 200 Hz transitions | real part | AGC (2 ms attack, 250 ms hold, 0.6 s release, ×3000 max), ×4 to 48 kHz |
| CW | as SSB | ±bw/2 (250 / **500** / 1000 Hz) | × 700 Hz BFO, real part | as SSB |

Multiply-adds per input sample at 1.2 MS/s (from `costPerSample`, test `receiver_cost_budget`): WFM 50, NFM 17, AM 19,
USB/LSB 13, CW 15.

### Stereo

The multiplex is 0.9 × [(L+R)/2 + (L−R)/2 · sin 2ωt] + 0.1 · sin ωt (+ RDS). The PLL mixes the multiplex with
e^−jθ, low-passes I and Q with two one-pole stages at ~300 Hz and drives θ with a PI loop (ωn = 2π · 15 Hz, ζ = 0.707).
It locks with cos θ on the pilot, a quarter cycle after sin ωt, so the 38 kHz reference is sin 2ωt = −sin 2θ: the
difference channel is −2 · mpx · sin 2θ. The pilot phase of the **current** sample feeds the mixer, the 38 kHz and
the RDS references (using the updated phase, one sample ahead, cost 57° at 38 kHz and failed the separation test).
Stereo is on when the pilot amplitude passes 0.035 (on air ~0.09) with the I arm positive and |Q| < I/2.

### RDS (`rds.cpp`)

- The 57 kHz subcarrier is locked to the pilot's third harmonic and one bit is 16 pilot cycles, so the carrier and the
  bit clock come from the PLL: mpx × e^−j3θ, ÷5 to 48 kHz, low-pass 2.4 kHz (stop 4 kHz: the top of L−R lands at 4 kHz).
- Each pilot cycle is integrated into one of 16 slots. For each of the 16 possible bit starts the biphase metric
  (first 8 slots − last 8) is kept as an energy average; the strongest wins (with 1.3× hysteresis, checked every 32
  bits). The carrier phase is half the angle of the averaged squared metric (BPSK), its 180° doubt removed by the
  differential code.
- Blocks: 26 bits, the remainder modulo x¹⁰+x⁸+x⁷+x⁵+x⁴+x³+1 equals the offset word (A 0x0FC, B 0x198, C 0x168,
  C′ 0x350, D 0x1B4). Sync needs two blocks at the right distance; 30 bad blocks out of 40 lose it.
- Groups used: 0A/0B (PS), 2A/2B (radio text, A/B flag clears it), 4A (clock), PI changes reset the station.

### Squelch and SNR

The channel's mean power after its filter, against the spectrum's noise floor scaled to the channel's width:

SNR = P_channel − (floor_bin + 1.6 dB + 10 log₁₀(bw / (bin width × ENBW)))

The floor is the 30th percentile of the dB bins, about 1.6 dB under the mean noise power (*measured* on white noise,
test `squelch_noise_and_signal`: noise alone reads 0.9 dB). The squelch opens at SQL dB and closes 2 dB lower after
3 blocks. The scanner uses the same scale (`channelSnr`).

## 4. Spectrum and waterfall (`fft.cpp`, `app.cpp`)

- 8192-point FFT, 4-term Blackman-Harris (ENBW 2.0044 bins), 2 FFTs averaged per frame, 15 frames/s (*design*);
  a full-scale tone reads 0 dBFS (test `spectrum_levels`). A frame measured before a retune is dropped (`gen`).
- The scope shows the floor − 6 dB to the floor + 50 dB. Waterfall rows map the floor − 3 dB … + 45 dB to the palette
  graphite → steel → dark yellow → #FFCC00 → white.
- The window: zoom ×1 shows 90 % of the dongle's band around its centre; ×2 / ×4 / ×8 centre on the VFO, clamped to
  the band. Its left edge is snapped to whole pixels, so moving it shifts the waterfall's history by whole pixels.

## 5. Tuning (`app.cpp`)

- The VFO moves inside the dongle's band in software (the NCO); the dongle is retuned only when the channel would
  leave ±(0.45 × rate − bw/2), or come within bw/2 + 4 kHz (≥ 6 kHz) of the centre in the narrow modes (the DC
  blocker would eat an AM carrier there).
- A retune puts the VFO a quarter band from the centre on the side it was moving to (a typed frequency: above), so
  tuning on in the same direction has room: at 1.2 MS/s, WFM retunes every other 100 kHz step.
- Steps snap to their grid (8.33 kHz = 25/3 kHz exactly); typed values are MHz, kHz with K, and plain numbers above
  1766 are taken as kHz.

## 6. Scanner

- **Band:** the band is cut into chunks of 0.8 × rate. For each chunk the dongle is retuned, two spectrum frames are
  skipped (samples still in flight), then the channels on the band's grid are judged with `channelSnr` from one
  frame. The first channel at or above the threshold (SQL, 10 dB when SQL is off) above the resume point is held:
  the VFO goes there and the audio opens. Everything a frame covers also fills the band scope (320 columns over the
  whole band).
- **Hold:** after 400 ms to settle, 2.5 s below threshold − 2 dB resumes the seek above the held channel. Skip (C /
  right), lock out (L), pause (Space), listen (Enter).
- **Memories:** each memory in turn, 350 ms dwell (600 ms after a retune), held on the receiver's own SNR.

## 7. ADS-B (`adsb.cpp`)

- 2 MS/s, centre 1090 MHz, full gain unless set by hand (`main.cpp`). Magnitudes from a 64 K table.
- Preamble: pulses at samples 0, 2, 7, 9, quiet at 4, 5 and 11 – 14 (dump1090's test). Bits: the half-chip with more
  energy. CRC-24 (0xFFF409); DF17/18 with one wrong bit (not in the DF field) are fixed from a syndrome table.
- DF11 (address), DF17/18 (identity, position, velocity), DF4/20 altitude and DF5/21 for addresses already known
  (address parity).
- Positions: global CPR from an even/odd pair within 10 s; else local from the aircraft's last position (< 60 s), or
  from the receiver's position; a jump over 100 NM in 30 s is rejected. Distance and bearing by great circle from
  the receiver (SETUP › RX LATITUDE / LONGITUDE). Aircraft unheard for 60 s are dropped.
- Checked against the reference messages of *The 1090 MHz Riddle* (J. Sun): KLM1023, 52.2572° N 3.91937° E at
  38 000 ft, 159.2 kt / 182.88° / −832 ft/min, 375 kt TAS / 243.98°.

## 8. rtl_tcp (`rtltcp.cpp`, `server.cpp`)

Header `RTL0`, tuner type (6 = R828D), gain count, then raw IQ; 5-byte commands 0x01 – 0x0E (frequency, rate, gain
mode, gain, ppm, IF gain, test mode, RTL AGC, direct sampling, offset tuning, xtals, gain index, bias tee) go to the
dongle. One client; the queue (8 MB) drops whole buffers when the client falls behind and counts them. It listens only
on the RTL-TCP screen, with no password, like rtl_tcp.

## 9. Sound (`audio.cpp`)

`aplay -D plughw:CARD=<first non-HDMI card>,DEV=0 -t raw -f S16_LE -r 48000 -c 2 -B 100000`, fed from a 1 s ring. The
pipe is shrunk to 4 KB (21 ms). The writer starts (and restarts after running dry) with 60 ms queued, and drops or
repeats one frame per 10 ms chunk when the queue drifts ±40 ms from 60 ms (the dongle's and the codec's clocks
differ). Recording writes the same 48 kHz stereo into a WAV (`~/sp01/recordings/YYYYMMDD-HHMMSS_<MHz>MHz_<MODE>.wav`).

## 10. CPU budget

*Measured* with `sp01 --selftest` (synthetic IQ, no dongle):

| Mode at 1.2 MS/s, with the spectrum | CardputerZero (Cortex-A53, 1 GHz) | Development PC (Ryzen 9 5950X) |
|---|---|---|
| WFM stereo + RDS | 44.6 % of one core | 4.0 % |
| NFM / AM | 23.1 % / 23.4 % | 2.0 – 2.1 % |
| USB / LSB / CW | 21.0 % / 21.0 % / 21.4 % | 2.0 – 2.1 % |

The DSP thread fits on one of the four cores with room to spare; drawing, USB and audio run on others. With the real
dongle and the screen running (WFM at 1.2 MS/s), the whole process took 57 % of one core in `ps`, and the CPU as a whole
was 82 % idle. If a mode ever gets too heavy, 0.96 MS/s cuts the chain's cost by about a third. Build flags: `-O3 -mcpu=cortex-a53` and relaxed float rules (no `-ffast-math`) so the FIR dot products vectorise.

## 11. Parameters (`settings.h`, `~/.config/sp01/sp01.conf`)

| Key | Default | Range |
|---|---|---|
| freq | 100100000 | 500 kHz – 1766 MHz |
| mode | WFM | WFM NFM AM USB LSB CW |
| bw.MODE | 0 (mode default) | the mode's choices |
| step.MODE | 100k, 12.5k, 10k, 100, 100, 50 | the step list |
| volume | 60 | 0 – 100 |
| squelch | 0 (off) | 3 – 40 dB |
| gain | −1 (AGC) | tenths of a dB |
| ppm | 0 | ±200 |
| rtlagc | 0 | 0 / 1 |
| rate | 1200000 | 960000, 1200000, 1440000, 1920000, 2400000 |
| deemph | 75 | 75 / 50 µs |
| stereo | 1 | 0 / 1 |
| zoom | 0 | 0 – 3 (×1 – ×8) |
| tcpport | 1234 | 1024 – 65535 |
| lat, lon | unset | the receiver's position |
| adsbrange | 1 (25 NM) | 10, 25, 50, 100, 200 NM |
| mem | – | `freq,MODE,bw,name`, up to 50 |

The bias tee is never saved: it starts off.

## 12. Tests (`core/test`)

40 tests, closed loop where it matters: FIR design and decimation, FFT levels, WFM mono (SNR > 30 dB), stereo
separation (> 25 dB), RDS station name and text from a synthetic multiplex, NFM, AM, SSB sideband rejection (> 30 dB),
CW pitch, squelch on noise and on a carrier, ADS-B reference messages, demodulation of synthetic pulse-position IQ and
the one-bit fix, rtl_tcp framing, settings, steps and typed frequencies, the VFO and retune rules, menus, memories,
and the scanner holding on a synthetic airband station.

## Check on hardware

Seen on the user's CardputerZero (2026-12-01, `sp01 --info` and `--selftest` over SSH, no dongle plugged in):

- The `.deb` installs; the binary runs on Debian 13 (trixie).
- The framebuffer is found: `/dev/fb0` 320 × 170, 16 bpp, red at bit 11, stride 640.
- The keyboard is found, and so is the sound card: `aplay -D plughw:CARD=ES8389Audio,DEV=0` (not HDMI).
- The DSP chains decode on the A53: stereo, RDS and the ADS-B reference messages. The load is in §10.

Seen with the RTL-SDR Blog V4 plugged in (2026-12-01):

- The dongle enumerates through the GL852G hub at high speed ("RTLSDRBlog Blog V4"), with no power errors in `dmesg`.
- `dvb_usb_rtl28xxu` is not loaded (the package's blacklist), and the udev rule gives the device node mode 0666.
- The app starts from the launcher's menu, streams, and plays through `aplay` on the ES8389. The process takes 57 % of
  one core (§10).
- The user tuned the radio on the device and confirmed it all works: "Tudo funcionando".

Not verified yet:

1. The bias tee: its extra 180 mA on top of the V4's 250 – 270 mA (the port's limit is not in M5Stack's docs).
2. Reception beyond broadcast FM: airband AM, HF through the upconverter, ADS-B range.
3. rtl_tcp with SDR++ / SDR# over the device's Wi-Fi (2.4 MS/s is ~4.8 MB/s: Wi-Fi may need 1.2 – 1.92 MS/s).
4. Heat over a long session: the V4 and the CM0 together in a pocket device.
