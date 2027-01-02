# 26 Status pages (SHOW STATUS)

The SHOW STATUS key on the AI-64 screen: pages of text in place of the grid, after the LC series operator's manual (chapter 16),
and one about the adapter and the two computers. Written 2026-12-29.

| Part | Where |
|---|---|
| The pages, the questions to the adapter | `sw/scopegui/status.cpp` |
| Drawing | `sw/scopegui/lcscreen.cpp`: `drawStatus` |
| What the adapter says of itself | `sw/app/adaptertest/board.c`: `about` |
| The build in the firmware and in its image's name | `sw/Makefile`: `FW_BUILD`, `sw/rtems/mk-uimage.sh` |

## 1. Use

SHOW STATUS opens the STATUS menu; RETURN or the key of another menu goes back to the grid. As on the LC, the list takes the places
of two MENU keys: MENU 1 goes up in it, MENU 2 down. The acquisitions go on, and the knobs and keys work: Acquisition shows what they
set. On the keyboard: I.

| Page | From the original | New | Left out |
|---|---|---|---|
| Acquisition | V/div, offset, coupling, bandwidth, probe attenuation; time base; trigger; delay | trace, Channel Use, Peak Detect, a SMART trigger's condition, sweeps/s, the time between segments, persistence | |
| System | model, versions, memory | **every version of ours**: adapter firmware with its build and commit, RTEMS, scope screen, start service, the front panel's 68HC05; the calibration in use and when the zeros were last found; the display computer | serial number and options (in the CPU card's memory), option keys |
| Text & Times | trigger times of a sequence's segments, since the first and in between | without Sequence: the last 20 acquisitions | user text |
| Waveform | time, scales, coupling, record type, segments; MENU 5: Channels or Zoom+Math | highest and lowest value, OVERFLOW and UNDERFLOW | memories M1-M4 |
| Memory Used | what the records take | the acquisition memory, persistence maps, both computers | CLEAR M1-M4 |
| Adapter | | state, uptime and last reset, clock, temperature, bus clocks, DMA, link, frames and kB/s, failed commands; the display computer's processor use, temperature and address | |

- Highest and lowest are of the points on the screen, not of the whole record.
- **Text & Times:** knob 2 scrolls, 10 segments a step. The dates are those of the display computer's clock at the end of the
  sequence, minus the times by the scope's clock. The adapter keeps the times of one sequence only: with this page open the next
  sequence waits until they are read.
- **Temperature:** the adapter's is that of its clock chip (DS3231), measured every 64 s; the display computer's is its hottest sensor.
- **Processor use** is counted from `/proc/stat` between two looks. The load average is no use here: it stands at 2 on the AI-64 while its
  processors are 92 % idle.
- **Silent addresses:** bus accesses that nothing answered. `id` and the start make some on purpose; a number that grows later is a sign
  of trouble.
- **Calibration:** name, version and the checksum at the end of the file, to compare with a copy, and the day it was saved. A file saved
  before the adapter had a date (§4) shows none.
- **Clock:** the BBB's date and where it is from: its clock chip at boot, or set by the network since (§4).

## 2. Versions

- **Adapter firmware:** `make` puts date, time and commit into the program (`FW_BUILD`, a `+` when `sw/` differs from the commit), and
  `mk-uimage.sh` names the image after the same time: MMDD-HHMM, as in these documents. `about` and the first line on the console
  say it.
- **Scope screen, start service:** the package versions in the image's package list (`/var/lib/opkg/status`), with the day they were
  installed. On a desktop there is none.

## 3. The adapter's `about`

Lines of a name and its values, from memory and the clock chip, nothing on the scope's bus:

| Line | Values |
|---|---|
| `firmware` | date, time, commit of the build |
| `system` | RTEMS version |
| `uptime`, `reset` | seconds; the reset before |
| `board` | model; `ready`, `waiting` (no `lc584 init` yet), `off` (no `ad init` yet) |
| `time` | the BBB's date and time, UTC; from the `chip` at boot, `set` since, or `none` |
| `calibration` | file, version, checksum, and the file's date if it has one |
| `clock` | BCK, HBCKC in MHz, ns between them; none: from the oscillator X1 |
| `gap`, `dma` | ns between reads; 1: samples by DMA |
| `silent` | accesses without an answer |
| `memory` | samples of the record, and the most an input can have with all four |
| `dead` | the last sequence: µs between segments, mean and most |
| `heap` | bytes free, in all |
| `temperature` | °C |

- It does not take the lock of the other commands, so that no sequence waits for it. Only the temperature needs it (the I2C bus): it
  is an earlier one while the lock is taken or a sequence runs.
- The screen asks every 2 s while one of the pages that need it is open. The question does not count as a setting on its way
  (`ScopeLink::ask()`), so averages and parameters go on.
- A firmware without `about` answers "command not found"; the pages say so and show the rest.

## 4. The clock

The adapter's DS3231 (I2C2, 0x68) keeps the time for both computers, in UTC. The AI-64 has no clock chip that runs.

- **With a network:** the AI-64 gets the time by NTP. `lc-adapterd` then sends `rtc set` after each start of the BBB and once a day. It
  sends it as a second begins, and again if the answer took more than 0.5 s, since the command waits for a running acquisition.
- **Without:** `lc-adapterd` asks the freshly booted BBB (`about`) and sets the AI-64 by it, if the BBB has a time. When the network comes
  after all, its time goes over both.
- **BBB:** takes its date from the chip at boot, unless the chip's OSF bit says that it has stopped, and from `rtc set`. Files on its card
  get this date (UTC). `rtc` shows both clocks.
- **Battery:** J8, a CR2032 (docs/12), fitted 2026-12-30. Without one the chip runs as long as the scope is on: the time survives a
  restart of either computer, not the scope's power switch. The software is the same with and without. The chip cannot report
  its battery: a flat one shows as "none in the adapter" in the log of `lc-adapterd` after a power-off.
- Code: `sw/board/ds3231.c` (host test: every day of 2000-2099), `date_from_chip()` and `rtc` in `sw/app/adaptertest/board.c`,
  `take_time()` and `give_time()` in `lc-adapterd`.

## 5. State

- Pictures of every page against a stand-in adapter and with simulated signals: single, sequence (also with more segments than lines),
  roll, demodulation, stopped, an adapter with older firmware.
- On the scope 2026-12-29 (firmware 1229-2029, scopegui r0.51): all pages with the real adapter; a 10 kHz generator on channel 1 gives
  100.000 µs from segment to segment, as `seq584 times` lists them, also with 50 segments and knob 2; 12 silent accesses after the start
  and no more later. Texts of the System page and the processor use corrected in r0.52, installed and checked the same day.
- The clock (§4) on the scope 2026-12-29 (firmware 1229-2053, `lc-adapterd` r0.3, scopegui r0.53): the first BBB start found the chip
  without a time, the service set it within 0.01 s of the second, and the next start took the date from it. Without a network only
  tried as a dry run (`lc-adapterd --settime`, prints instead of setting) and against a stand-in BBB.
- The battery on the scope 2026-12-30: after 65 minutes switched off the BBB took its date from the chip, and `lc-adapterd` set the
  AI-64, 3886 s behind, by it before the network was there. The network time 36 s later agreed within a second.
