# LC584 first-acquisition prototype

Host scripts that drove the first LC584 acquisition on 2026-12-13, one register write at a time over the adapter
command port (`tools/bbbcmd.py`, BBB at 192.168.1.42). The C version is `sw/model/lc584.c`; results are in
docs/12 §11.3 and §11.4, and the sequence in docs/04 §6.

| File | What |
|---|---|
| `lc.py` | register helpers (byte writes, big-endian words, window select, serial frames) |
| `stageA.py` | set-up: MTC428, MNX427, MAM424 write-all check, MCG426, MTB411 |
| `stageB.py` | arm, stop, place the record, transfer, read the buffers; `stageB.py [N]` |
| `stageC.py` | digitizer trims, front ends and the internal calibration square wave; `stageC.py [Hz]` |
| `stageA_2026-12-13.txt`, `stageB_2026-12-13.txt` | the logs of that run (N = 10000) |
| `stageC_2026-12-13.txt` | the log of stage C at 4.7 MHz |

The scripts write to the acquisition board. Run stage A before stage B after a power-on.

Stage C takes its records with the firmware's `lc584 acq`, so it needs `lc584 init` first. It switches the
front-end relays to the calibration position and back, and leaves the board as it found it. Firmware 1213-1359
latches only BA16..12 of a serial device address, so `lc.py` sends the frames for 0x3441_B400, B800 and BC00 bit by
bit through `ad ctrl` (`ser_raw()`). Firmware from 1213-1458 latches BA11..10 as well; `ser_raw()` works with both.

The calibrator latch bit 4 must be set before the DDS is loaded (`nco()`), as stage C does: with the bit clear for
0.5 s the DDS has lost its word and takes no new one (docs/chips/lc584/calosc_beep.md §5).

## Gain calibration with the CAL signal (`gaincal/`)

Host scripts for the gain calibration of one input with the CAL BNC cabled to that input; the method and the results
are in docs/12 §11.14 (channel 2 input), §11.15 (channel 3 input), §11.16 (channel 4 input) and §11.17 (channel 1
input). They use the firmware's `lc584` commands over the command port (BBB at 192.168.1.43, `HOST` in `gcal.py`)
and need `lc584 init` and the set-up of §11.14 first. They write to the front end, the DACs and the calibrator
latch of the acquisition board. Run them from the folder, one at a time.

| File | What |
|---|---|
| `gcal.py` | shared helpers: the two steady CAL levels, the step between them, centring, place averaging, tiles |
| `fecal.py <frame>` | the whole run for one input, 26 minutes; writes `cal_frame<k>.json` |
| `fecal.py <frame> --reuse [--curves]` | takes the ADC trims and the ×1 curve (`--curves`: all curves) from that file |
| `fecal.py <frame> --trim160` | §11.17: finds the ADC trims on a step of 160 counts, the size in the settings |
| `pre.py` | the state before a run: the front-end words and two records of every channel; changes no setting |
| `daccal.py <frame> <gain>` | the CAL levels below 1 V against the level at 0x3FFF; writes `caldac.json` |
| `closure.py <frame>` | closure test of the finished table; writes `closure_frame<k>.json` |
| `sqcheck.py`, `warm.py` | the 1 kHz square wave against the steady levels; warm-up monitor |
| `att.py`, `att2.py`, `dnl.py`, `relax.py`, `span.py`, `gdep.py`, `phase.py` | the single tests behind §11.14 |
| `oscan.py`, `orelax.py`, `odrive.py` | §11.15: level and noise at 2 mV/div; after an offset jump; after an overdrive |
| `ocarry.py <frame> [gain] [passes]` | §11.15: the steps of the offset DAC round 0x2000; `ocarry_frame<k>.json` |
| `noise.py <frame>` | §11.16: noise at the gains of 2 mV and 5 mV/div, ground level; writes `noise_frame<k>.json` |
| `adcstep.py <frame> [V/div]` | §11.16: the four ADCs against the size of the step; writes `adcstep_frame<k>*.json` |
| `rep.py <frame> [V/div]` | §11.16: one gain code read 12 times through two attenuators; `rep_frame<k>_*.json` |
| `doc/` | `frag.py` prints the tables of the docs from the JSON files; `mk12.py`, `docs_v4.py` built the text |
| `doc/mk15.py`, `doc/docs_ch3.py` | the same for §11.15 (channel 3 input) |
| `doc/mk16.py`, `doc/docs_ch4.py` | the same for §11.16 (channel 4 input) |
| `doc/mk17.py`, `doc/docs_ch1.py` | the same for §11.17 (channel 1 input) |
| `*.json`, `*.log` | results of 2026-12-13/14 for the channel 2 input (front-end frame 1, record 3) |
| `*_frame2*.json`, `*2_v4.log`, `sqcheck2*.log`, `o*2.log` | results for the channel 3 input (frame 2, record 2) |
| `*_frame3*.json`, `*3_v4*.log`, `sqcheck3*.log` | results for the channel 4 input (frame 3, record 4) |
| `ocarry3.log`, `noise3.log`, `adcstep3*.log`, `rep3.log` | the single tests on the channel 4 input |
| `*_frame0*.json`, `*0_v4.log`, `sqcheck0*.log` | results for the channel 1 input (frame 0, record 1) |
| `ocarry0.log`, `noise0.log`, `adcstep0*.log`, `rep0.log` | the single tests on the channel 1 input |

`cal_frame1_v3.json`, `closure_frame1_v3.json` and `caldac_v3.json` are the run of the morning of 2026-12-14 with
single-place readings, which §11.14 compares with.
