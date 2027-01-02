# LeCroy-Adapter

A replacement CPU for old LeCroy digital oscilloscopes: the LC584 and the 93xx family (9304, 9314, 9374). A
BeagleBone Black sits on an adapter board in the CPU slot and runs the instrument's acquisition hardware over the
original backplane.

This repository contains:
- **the adapter board**, revisions C, D and D1;
- **the firmware**, on RTEMS 7, plus host tools;
- **the reverse-engineering notes** behind both.

**Videos** of the project: [youtube.com/@HerdingElectrons2](https://www.youtube.com/@HerdingElectrons2)

The adapter board connects the BBB's GPMC bus to the scope's 68k-style backplane with 74-series logic and no
CPLD or FPGA. It has a PAGE/CTRL/STATUS register set, Intel→Motorola strobe logic, DSACK→WAIT and a bus time-out.

![Frequency response of the LC584's channel 4 up to 2.4 GHz, measured through the adapter: 3 dB less at 1.21 to 1.32 GHz](docs/img/lc584_response_2400mhz.png)

*The LC584 on the adapter has its full bandwidth of 1 GHz. Measured with sine waves of a Racal 3271 signal generator
([how](docs/lc584/generators.md), §11.57); above 1.2 GHz the generator's own level is good to 1.6 dB.*

![The LC584's new screen: the rising edge of its CAL output at 100 ps/div, RIS at 50 GS/s, 50 Ω](docs/img/lc584_ris_50gs_50ohm.png)

*The new screen (`sw/scopegui`) at its fastest time base: the edge of the scope's own CAL output at 100 ps/div and 50 Ω. Each dot is an acquired point, 20 ps
apart: RIS puts them together from many triggers of a repeating signal, here to 50 GS/s ([how](docs/lc584/acquisition.md), §11.26).*

## Status (2027-01-01)

| | |
|---|---|
| **Rev C board** | Built (ordered 2026-10-25). Runs in a 9304 and a 9374: identification, front end, calibration, trigger, time base and acquisition are being brought up (`docs/16`, `docs/18`, `docs/19`). |
| **Rev D board** | Built; runs in a 9314 and an LC584 since 2026-12-12 (`docs/12` §11). Turns the rev C bodges into parts and moves the BBB and J1 for the LC584's shield. Open on the 9314: MTB411 reads are stable only about 600 ns into the cycle. |
| **Rev D1 board** | Rev D with side cut-outs at J1, the battery connector on the top side and a cleaned-up silkscreen. Fab files are done; not ordered yet (`docs/12` §9). |
| **LC584** | Acquires on all four channels, 2 GS/s each, and 8 GS/s on one input. The gain of all four inputs is calibrated with the CAL signal (`docs/12` §11.3–11.17). The firmware sets V/div from that table (with the ADC trims, kept on the µSD card) and reads the CAL level to 0.1 % from 5 mV to 1 V/div; it serves live frames on the wave port, 40 to 247 frames/s on four channels (`docs/12` §11.18). Inputs at 1 MΩ or 50 Ω, DC, AC or grounded, with the attenuation read from the probe's coding ring (§11.41; the cut-off of an overloaded 50 Ω input has not been tried with a real overload). An AP020 FET probe on the ProBus connector is recognised and set over its I²C bus: coupling, and its own offset, written for its full ±20 V at the tip and measured to 1 V (§11.43; AP021 and AP022 are of the same kind, not tried). The scope finds its inputs' zeros by itself after the start (§11.42) and again as often as they drift, after a minute to an hour (§11.46; a cold start has not been logged yet). Time bases down to 10 s/div through the MTB411 divider, with a roll mode from 100 ms/div (§11.19, §11.21–11.22); any V/div from 2 mV to 10 V (VAR, §11.20); full-rate records of one channel, 65535 samples in about 90 ms (`docs/23`). A hardware edge trigger on all four channels, its level corrected per channel and slope (§11.23, §11.30, §11.36), and the SMART triggers: pulse width, interval, dropout, runt and slew rate (§11.27–11.32). The edge trigger has the couplings DC, AC, LFREJ, HFREJ and HF, hold-off by time or events and the slope Window, tried on channel 4 (§11.47–11.49), and triggers on the mains and on the external input, 1.2 V or 6 V, 1 MΩ or 50 Ω, its mark within 0.3 ns (§11.50, §11.52; the cut-off of an overloaded 50 Ω input has not been tried there either). With a signal generator on channel 3 each SMART type finds only its own odd pulse, hold-off keeps to the first pulse of a burst, and the couplings have their corners at 49 kHz (HFREJ), 55 kHz (LFREJ) and 4.9 Hz (AC) (§11.51). Records up to 2 M samples a channel, 8 M on one; Channel Use (4 GS/s on two channels, 8 GS/s on one), Sequence with 30 µs of dead time between segments, and RIS (§11.24–11.26, §11.45). The MNX427 chips give the extremes of every screen column (Peak Detect), a histogram and the level crossings of every sample in the record (§11.33–11.35). For persistence one request brings many sweeps: about 1530 a second on four channels at 5 ns/div with a 5 kHz signal (1250 before the faster bus; 580 with the drawing then, §11.37). A clock generator breakout on the adapter runs the acquisition board's bus clock at 32 MHz, as the original CPU card does, and the BBB's DMA controller reads the samples: 567 ns each, also when some are skipped, 884 before (§11.38–11.40); the screen goes down to 1 ns/div with four channels, 500 ps/div with two, 200 ps/div with one and 100 ps/div with RIS, with sin(x)/x between the samples (§11.26, `docs/20`). The frequency response of channel 3 has been measured up to 100 MHz (§11.54): the 25 MHz limit has its corner at 22.8 MHz, and at 1 MΩ 2 to 50 mV/div are flat but for the open cable of the test; 100 mV to 10 V/div lose 2 to 3 dB at 70 to 100 MHz, and why is open. At 50 Ω the scope has its full bandwidth: 3 dB less at 1.21 to 1.32 GHz, depending on V/div, on channels 1 and 4 (§11.55, §11.57), and the edge trigger with the coupling HF works up to 1.3 GHz (§11.56). The trigger mark is corrected per input and channel use, to within 23 ps once the scope is warm; in the first ten minutes after a cold start it is off by up to some 0.16 ns more (§11.44). |
| **Firmware** | RTEMS 7 on the BBB. A bring-up shell, telnet and a script port over the network, in-place updates, the front-panel link and HDMI output (`sw/README.md`, `docs/17`). A USB CDC Ethernet link to a BeagleBone AI-64 host, with the front panel's key and knob events on TCP port 5002 (`docs/17` §4.7, `docs/20` §7). The adapter's DS3231 keeps the time for both computers (`docs/26` §4). |
| **Screen / UI** | Portable C core (`docs/20`). Runs in a Qt6 desktop mock-up of the 93xx front panel, and full screen on a BeagleBone AI-64 in the LC-series screen layout, driven by the LC584's own front panel over the USB link (`sw/scopegui`, `docs/20` §7). It shows the LC584's live traces from the adapter's wave port (`--sim` for simulated ones), the processing traces A–D with FFT (`docs/22`), cursors and 38 waveform parameters with statistics, on the LC584 most of them from every sample of the record (`docs/24`), analog and color-graded persistence (`docs/25`), and a demodulator that shows the constellation of a BPSK, QPSK, 8PSK or 16-QAM carrier with its EVM and MER (`docs/23`), tried with a real carrier from a signal generator. The screen's brightness and contrast are set in DISPLAY SETUP, and so are the settings of the iPad 3 panel's controller board, by DDC/CI over the DisplayPort link (`docs/20` §7); the backlight itself cannot be dimmed yet (§8). AUTO SETUP finds V/div, offset, time base and trigger by itself, tried on one channel with 11 CAL signals and 20 of a signal generator (`docs/20` §7). SHOW STATUS opens pages of text about the acquisition, the versions, the trigger times, the memory and the adapter (`docs/26`). The instrument starts by itself: a service on the AI-64 reboots the BBB and runs the start commands (`sw/ai64/README.md`). UTILITIES, POWER OFF shuts both boards down and switches the LC584's supply off (`docs/20` §7). |

## Layout

| Path | What |
|---|---|
| `hw/lc584gpmc_revC/` | Rev C adapter as built: KiCad 10 project, generator scripts, BOMs, the fab files as ordered |
| `hw/lc584gpmc_revD/` | Rev D adapter: the same flow. The routed board is rev D1; fab files are in `fab/` (rev D) and `fab/revD1/` |
| `hw/front_panel_9374/` | 9374 front frame that takes an iPad 2 9.7" LCD in place of the CRT: FreeCAD script, STEP, STL print parts (`docs/21`) |
| `hw/front_panel_lc584/` | LC584 frame that takes an iPad 3 9.7" LCD in place of the CRT: FreeCAD script, STEP, STL print parts |
| `sw/` | Adapter firmware (RTEMS 7, BBB), host tests, Qt6 panel mock-up, the AI-64 scope screen (`scopegui/`), waveform math, parameters and the demodulator (`math/`) and the AI-64's Yocto layer (`ai64/`); see `sw/README.md` and `sw/ai64/README.md` |
| `tools/` | Network client for the adapter, front-panel capture decoder, the LC584 floppy-boot test rig (`lc584_test/`), the LC584 acquisition and gain-calibration scripts (`lc584_proto/`), tests of the LC584 with a Rigol DG800/DG900 signal generator (`gen584.py`, `ext584.py`, `demod584.py`, `auto584.py`, `freq584.py`) and modulated carriers to play by hand (`dgmod/`), tests up to 2.4 GHz with an HP 8657B or a Racal 3271 over GPIB (`freqhp.py`, `hfhp.py`), the response of a filter between two cables (`filter584.py`), Ghidra scripts, font generator |
| `docs/` | Reverse-engineering notes and design documents; the index is `docs/README.md`. `docs/12` §11 lists the files of all sections named "§11.x": how the LC584's functions work is in `docs/lc584/`, the diaries are in `docs/log/` |

## Building

**Firmware.**
- Needs an RTEMS 7 `arm-rtems7` toolchain with the BeagleBone BSP and rtems-libbsd (`docs/17`).
- Set `RTEMS_PREFIX` to the toolchain prefix. The `/work/RTEMS/...` defaults in `sw/Makefile` are the author's.

```
make -C sw                 # build/adaptertest.exe, build/hdmitest.exe
make -C sw images          # bootable µSD images
make -C sw/host            # host tests (gcc, ASan + UBSan), no hardware needed
cmake -S sw/scopepanel -B sw/scopepanel/build && cmake --build sw/scopepanel/build   # Qt6 mock-up
cmake -S sw/scopegui -B sw/scopegui/build && cmake --build sw/scopegui/build         # AI-64 screen, desktop build
```

**Hardware.** The KiCad files are generated: `circuit.py` is the source of truth for the netlist. The flow, run
inside a board directory, is:

```
python3 circuit.py                  # netlist + checks
python3 gen_sch.py                  # schematic sheets and project symbol library
python3 check_kicad.py              # ERC, KiCad netlist == circuit.py
python3 sim.py                      # logic simulation at 0.3x / 1x / 1.75x delays
python3 bom.py; python3 bom_lcsc.py # Digi-Key and LCSC BOMs
$KPY gen_pcb.py                     # placed board (KiCad python)
./route.sh                          # Freerouting 2.4.1 passes + grid finisher + pours + DRC -> lc584gpmc.kicad_pcb
```

`gen_pcb.py` picks gate and channel swaps for the layout and writes them to `swaps.json`, which `circuit.py`
reads. After a placement change, run the schematic steps again.

The flow needs:
- KiCad 10's `kicad-cli`, and a Python that can `import pcbnew` (set `KPY`, `KICAD_CLI`);
- the KiCad libraries (`KICAD10_SYMBOL_DIR`, `KICAD10_FOOTPRINT_DIR`);
- Java with Freerouting 2.4.1 (`FREEROUTING="java -jar /path/freerouting-2.4.1.jar"`).

`docs/12` §9 describes the flow.

**Front frame.** Run `freecadcmd hw/front_panel_9374/front_panel.py`. It rebuilds the STEP, the STL print parts,
the fit report and the previews from the parameter table `P`. Every value in `P` carries its source tag (`docs/21`
§6). The knob meshes come from a local archive that isn't published. Without it, the knobs are cylinders, which
is all the STEP holds anyway.

The LC584 frame works the same way: `freecadcmd hw/front_panel_lc584/front_panel.py`. It cites the author's photos
and a scan of the LCD, which aren't published; the script doesn't read them.

## What is not here

- **LeCroy material:** firmware images, service manuals, schematics, and the Ghidra databases built from the
  firmware. The docs refer to these by name (for example `extracted/...`, `manuals/...`) because they were
  written against them.
- **Earlier designs:** the rev A/B boards (CPLD/FPGA based, `docs/07`, `docs/10`, `docs/11`), whose KiCad files
  stayed in the working repository.

## Safety

The adapter plugs into a live instrument's backplane and power supplies. Check the rev C/rev D differences
(`docs/12`) and the model notes (`docs/14`) before fitting a board to a particular scope. You use this at your
own risk.

## Licence

MIT, see `LICENSE`. Some third-party files keep their own licences; see `THIRD_PARTY.md`.

LeCroy is a trademark of Teledyne LeCroy. This project is not affiliated with or endorsed by Teledyne LeCroy.
