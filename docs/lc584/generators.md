# LC584: measurements with signal generators

The triggers, the frequency response and filters with a Rigol DG992, an HP 8657B and a Racal 3271. The tools: `tools/README.md`.

Section numbers are those of [docs/12 §11](../12_gpmc_board.md), where the whole list is; code and tools name them as "docs/12 §11.x".

## 11.51 The triggers with a signal generator

A Rigol DG992 on another computer's USB, its output 1 by a plain cable on channel 3 at 1 Mohm, ±0.4 V, 200 mV/div (2026-12-31, firmware 1230-2044).

- **`tools/dg900.py`** controls the generator by SCPI through ssh and that computer's `/dev/usbtmc0`, or on that computer itself (`dg900.py :`); the user
  there needs a udev rule for it. Its class
  `Generator` takes levels as with nothing connected, so a 50 Ω input gets half of them and never more; it sets nothing beyond its limit, and
  switches both outputs off when it is done, whatever went wrong.
- **What this generator does otherwise than its guide says** [measured, firmware 00.02.06]:
  - Points of a waveform (`DATA:DAC16`) are signed 16-bit numbers with 0 in the middle, not 0 to 3FFF. It takes them in sequence mode only; in
    arbitrary mode its USB port drops out for a moment. That mode always is for both outputs.
  - After loaded points its sine is a quarter of the wave, over and over, also when set again; square, ramp and pulse are right. Sine, square,
    another sine, sine brings it back; the class does that.
  - After any command over USB its front panel is locked. The tools give it back when they end (the USB's "go to local").
  - Burst values are taken with burst on only; APPLy takes 30 MSa/s for a sequence, SRATe 60.
- **`tools/gen584.py HOST CH GENERATOR [odd] [bursts] [filters]`**, 40 s. All as it should be:
- **One odd pulse of each kind** in a wave of 320 pulses of 200 ns, 1 us apart. The test tells from a record where in the wave it was taken. Each
  trigger came 20 times of 20 at its own pulse and at no other, on average within 2 ns of its place (single ones scatter by 3 ns: samples of 10 ns):

  | Trigger | finds |
  |---|---|
  | width < 150 ns | the one of 100 ns |
  | width > 300 ns; < 500 and > 300 ns | the one of 400 ns |
  | width < 150 or > 300 ns | both of them |
  | negative width < 500 ns; interval < 700 ns | the extra pulse, 500 ns after the one before |
  | negative width > 1.2 us; interval > 1.5 us | the edge after the missing pulse and after the runt |
  | dropout > 1.4 us | 1.4 us after the last edge before those two |
  | runt between -1.2 and +1 div, any width and < 300 ns | the one of 0.4 of the height |
  | slew rate from -1 to +1 div > 50 ns | the one that rises in 200 ns; +14 ns, it rises in steps of 20 ns |

- **Hold-off with bursts** of 50 pulses of 1 MHz, one burst every 100 us:
  - Without one the triggers of a sequence come on any pulse, 32 to 68 us apart.
  - 60 us: all 100 us apart, on the first pulse of each burst.
  - 49 and 99 events: 100 and 200 us apart. 50 events: 101 us, and 151 us when the count goes over the end of a burst. 7 events: always a multiple
    of 8 edges.
- **The couplings with sine waves**, the distance between the highest and the lowest level that triggers against the wave's height:

  | Coupling | Height that is left | Corner |
  |---|---|---|
  | HFREJ | 5 kHz 0.97, 20 kHz 0.90, 40 kHz 0.77, 60 kHz 0.63, 100 kHz 0.44 | 49 kHz |
  | LFREJ | 15 kHz 0.26, 30 kHz 0.48, 50 kHz 0.67, 80 kHz 0.81, 1 MHz 0.99 | 55 kHz |
  | AC | 5 Hz 0.72, 10 Hz 0.89, 20 Hz 0.97, 1 kHz 1.00 | 4.9 Hz |
  | DC | 10 Hz 1.01, 1 MHz 0.99, 10 and 60 MHz 0.98, 100 MHz 0.96 | |
  | HF | 1 and 10 MHz 1.10, 60 MHz 1.14, 100 MHz 1.15: no hysteresis (§11.47) | |

  Half the hysteresis at 10 kHz is 0.12 divisions here; the 0.30 of §11.36 are for edges.
- Not tried: channels 1, 2 and 4 with it; a channel at 50 Ω. EXT: §11.52.

## 11.52 EXT with a signal generator

The same generator, output 1 on channel 3, output 2 on EXT, by cables of the same length (2026-12-31, firmware 1230-2044). Both outputs give the
same signal, so the channel shows where on it the trigger was. They are in step only if told so (`PHAS:SYNC`) after both are on.

- **`tools/ext584.py HOST CH GENERATOR [levels] [ext5] [marks] [small] [smart] [ohm50]`**, a minute. The level at which it triggers is taken from
  the time on a triangle of 2 kHz, without the channel's gain and offset.
- **Levels** against the one set, seven of them on each slope:

  | Input | rising | falling | at most |
  |---|---|---|---|
  | Ext, ±1 V | 0.996, −12 mV | 0.989, +19 mV | 32 mV off |
  | Ext5, ±4.5 V | 0.986, −54 mV | 0.983, +97 mV | 172 mV off |
  | Ext at 50 Ω, ±0.45 V | 0.997, −11 mV | 0.991, +19 mV | 24 mV off |
  | Window 0 ± 0.5 V | +0.486 V | −0.475 V | |
  | Window 0.2 ± 0.3 V | +0.487 V | −0.081 V | |

- **The smallest signal** that triggers every time: 80 mV peak to peak, at 1 and at 100 MHz. ±0.4 V trigger 10 times of 10 from 1 to 100 MHz.
- **Corners:** HFREJ 55 kHz, LFREJ 50 kHz, AC 5 Hz, as the channels'.
- **SMART types** on Ext: width < 150 and > 300 ns, interval < 700 ns, runt, slew rate > 50 ns, each 20 times of 20 at its own pulse (§11.51).
- **The mark was 5.87 ns early**, −5.8 to −6.1 ns by slope and range, 0.09 ns rms. With the cables changed over at the generator −5.7 to −5.9 ns: so
  this is the scope's, and the generator's outputs are 0.06 ns apart. 4.07 ns of it was the path's wrong sign. `LC584_EXT_SKEW_PS`, +1.8 ns, is the
  rest; where that comes from is open. With it (firmware 1231-1130) the mark is off by −0.09 to +0.26 ns, 0.09 ns rms.
- **The divider's relay:** the first trigger after a change from Ext to Ext5 was at any level, 8 or 9 times of 12; 50 ms later at the right one.
  `lc584_trig_set()` now waits 50 ms when a relay of EXT has moved: 12 of 12 first triggers are right, within 0.11 V at +3 V.
- **The whole test with firmware 1231-1130:** 0 bad, the other values as above.
- Not tried: the overload at 50 Ω; a mark against edges of other heights.

## 11.54 The frequency response up to 100 MHz

`tools/freq584.py HOST CH GENERATOR [ranges] [limits] [ohm50]`, 40 s: sine waves of the generator, output 1 on channel 3 by a plain cable, 1 MΩ
(2026-12-31, firmware 1231-1201). The height is that of the sine that fits the samples best. A second run gave the same within 0.04 dB.

- **1 MΩ, full bandwidth,** dB against 1 kHz, by the attenuator's position:

  | Attenuator | V/div | 1 MHz | 10 MHz | 20 MHz | 30 MHz | 50 MHz | 70 MHz | 100 MHz |
  |---|---|---|---|---|---|---|---|---|
  | /1 | 2 to 50 mV | 0.00 | −0.25 | −0.69 | −1.16 | −1.84 | −1.97 | −2.61 |
  | /10 | 100 to 500 mV | +0.09 | −0.30 | −1.06 | −1.77 | −2.79 | −3.52 | −4.35 |
  | /100 | 1 to 10 V | +0.13 | −0.14 | −0.92 | −1.68 | −2.96 | −4.04 | −5.43 |

  - The V/div of one position are alike within 0.2 dB; 2 mV/div is 0.5 dB lower at 100 MHz (the manual: 200 MHz there, at 50 Ω).
  - From 1 kHz to 1 MHz all are within 0.15 dB, so the attenuators are compensated.
  - At 1 kHz the height is −1.5 to +0.4 % off the generator's, which is good to 1 % + 1 mV.
- **This is not the scope's own curve.** The cable's end is open. The generator's edge reaches 92 % there, stays, and gets the rest 10 ns later, so
  something comes back from the generator's end. The generator itself is good to 0.3 dB up to 25 MHz and 1 dB above 40 MHz only.
- **At 50 Ω** (`ohm50`, the cable ends as it should, 40 mV to 1 V p-p at the input), dB against 1 kHz, and the 1 MΩ curves less that:

  | | 1 MHz | 10 MHz | 20 MHz | 30 MHz | 50 MHz | 70 MHz | 100 MHz |
  |---|---|---|---|---|---|---|---|
  | 50 Ω, mean of 10, 50, 100 and 500 mV/div | −0.04 | −0.12 | −0.20 | −0.26 | −0.34 | −0.86 | −2.53 |
  | 1 MΩ /1, less it | +0.05 | −0.11 | −0.47 | −0.87 | −1.45 | −1.05 | −0.07 |
  | 1 MΩ /10, less it | +0.13 | −0.18 | −0.86 | −1.51 | −2.45 | −2.66 | −1.82 |
  | 1 MΩ /100, less it | +0.17 | −0.03 | −0.71 | −1.41 | −2.62 | −3.18 | −2.90 |

  - The four V/div at 50 Ω are alike within 0.2 dB up to 70 MHz and 0.5 dB at 100 MHz; at 1 kHz they show 0.3 to 0.6 % less than half the
    generator's height.
  - **/1 loses nothing of its own that shows:** a dip of 1.45 dB at 50 MHz that is gone at 100 MHz is what an open cable of 5 ns at a source of 60 Ω does.
  - **The drop at 100 MHz** is there at 50 Ω and at 1 MΩ, 0.7 dB of it between 90 and 100 MHz, too steep for an amplifier made for 1 GHz. So probably it
    is the generator's end of the range, more than its data sheet allows. §11.55 confirms it, on channel 1: −0.5 dB at 100 MHz with another generator.
- **The difference between the positions is real:** at one and the same generator setting /10 is 0.5 dB below /1 at 20 MHz and 1.75 dB at 100 MHz, /100 0.5
  and 3.2 dB. Two models fit what is left, within 0.1 to 0.2 dB rms: 20 to 30 pF more at the input than /1 has, or a pole of the path's own at 100 to 130 MHz.
  A 50 Ω end at the BNC with the channel at 1 MΩ would tell them apart: 0.6 to 1 dB less than /1 at 100 MHz, or 2 to 3 dB.
- **The bandwidth limits** at 200 mV/div, dB against full bandwidth at the same frequency, so without the generator and the cable:

  | Limit | 10 MHz | 15 MHz | 20 MHz | 26 MHz | 30 MHz | 40 MHz | 60 MHz | 100 MHz |
  |---|---|---|---|---|---|---|---|---|
  | 25 MHz | −0.80 | −1.57 | −2.48 | −3.59 | −4.31 | −6.03 | −8.84 | −13.0 |
  | 200 MHz | −0.10 | −0.11 | −0.13 | −0.15 | −0.17 | −0.23 | −0.41 | −1.01 |

  25 MHz: 3 dB less at 22.8 MHz.
- The tool's limits for "bad" were set after the first run; they show a change, not that the manual's 500 MHz ("typical, at the probe's tip") are met.
- Not tried: the cable with a 50 Ω end at 1 MΩ, the other channels. Above 100 MHz: §11.55.

## 11.55 The frequency response up to 1.3 GHz

`tools/freqhp.py HOST CH GENERATOR [response] [limits]`, a minute: sine waves of an HP 8657B (100 kHz to 2060 MHz, over GPIB: `tools/hp8657.py`,
`tools/gpib/`), its RF output by a plain cable on channel 1 at 50 Ω, 2 GS/s (2027-01-01, firmware 1231-1201). The height is that of the sine of the known
frequency that fits the samples best, so it also counts above half the sample rate. The generator is flat within ±0.5 dB by its data sheet.

- **Full bandwidth,** dB against 10 MHz, the cable's loss included:

  | V/div | 1 MHz | 30 MHz | 100 MHz | 200 MHz | 300 MHz | 470 MHz | 700 MHz | 900 MHz | 970 MHz | 1030 MHz | 1100 MHz | 1200 MHz | 1300 MHz |
  |---|---|---|---|---|---|---|---|---|---|---|---|---|---|
  | 10 mV | −0.06 | −0.27 | −0.52 | −0.67 | −0.84 | −1.08 | −1.12 | −0.61 | −0.70 | −0.64 | −1.05 | −2.15 | −3.58 |
  | 50 mV | −0.19 | −0.21 | −0.43 | −0.74 | −0.85 | −1.20 | −1.23 | −1.13 | −1.21 | −1.17 | −1.44 | −2.61 | −4.03 |
  | 100 mV | −0.12 | −0.25 | −0.49 | −0.79 | −0.81 | −1.02 | −0.87 | −0.50 | −0.29 | −0.13 | −0.23 | −0.97 | −2.51 |

- **The scope has its 1 GHz:** 3 dB less only at 1260 MHz (10 mV/div), 1228 MHz (50 mV/div) and above 1300 MHz (100 mV/div).
- At 10 MHz the height is 0.3 to 0.45 dB below the generator's level, which is good to 1 dB.
- **The bandwidth limits** at 50 mV/div, dB against full bandwidth at the same frequency:

  | Limit | 10 MHz | 20 MHz | 26 MHz | 40 MHz | 100 MHz | 160 MHz | 180 MHz | 200 MHz | 300 MHz | 600 MHz |
  |---|---|---|---|---|---|---|---|---|---|---|
  | 25 MHz | −0.72 | −2.23 | −3.26 | −5.60 | −12.6 | −16.6 | −17.7 | −18.6 | −22.2 | −29.1 |
  | 200 MHz | −0.11 | −0.13 | −0.16 | −0.24 | −1.02 | −2.62 | −3.33 | −4.11 | −8.64 | −22.3 |

  25 MHz: 3 dB less at 24.6 MHz. 200 MHz: at 171 MHz.
- **The generator has a fault:** the 10 dB section of its attenuator sticks (known to its owner; switching it back and forth helps for a while). That day it
  did nothing: stepped by 1 dB with the scope left alone, its level is 10.0 dB too high
  from −7 (the highest tried) to −13 dBm and from −24 to −27 dBm (the lowest tried), at 10 and 970 MHz; at 1030 MHz the ranges begin 2 dB higher. In between
  it is right within 0.9 dB. This can change from day to day, and another section may stick too, so check the level before trusting it. The tools use −14 to −20.5 dBm only, and count any other level as 10 dB more for their limit.
- Never send this generator a GPIB clear message: it then resets its settings. It cannot answer anything.
- Channel 4, and up to 2.4 GHz: §11.57. Not tried: channels 2 and 3, 1 MΩ, 8 GS/s.

## 11.56 The edge trigger up to 1.3 GHz

`tools/hfhp.py HOST CH GENERATOR [marks] [small]`, a minute: sine waves of the HP 8657B (§11.55), −14.5 dBm, on channel 1 at 50 Ω, 2 GS/s, level 0,
rising edge (2027-01-01, firmware 1231-1201). Each time 20 triggered records; what counts is whether the trigger comes at the same place of the wave, since
one on noise comes anywhere.

- **The trigger after the rising edge's middle,** ns, at 3.3 to 5.1 divisions; AC is as DC within 0.04 ns:

  | Coupling | 50 MHz | 100 MHz | 200 MHz | 400 MHz | 600 MHz | 800 MHz | 970 MHz | 1100 MHz | 1200 MHz | 1300 MHz |
  |---|---|---|---|---|---|---|---|---|---|---|
  | DC | −0.03 | −0.01 | −0.04 | −0.01 | −0.05 | −0.20 | −0.39 | −0.50 | none | none |
  | HF | both edges | +0.05 | +0.05 | +0.06 | +0.06 | +0.06 | +0.03 | +0.01 | 0.00 | −0.01 |

  It varies by 0.01 to 0.02 ns rms, with DC by 0.04 ns at 50 MHz and around 1 GHz. At 1100 MHz DC's is known but for whole periods.
- **The smallest height** with which the trigger is at the same place each time, divisions, from a row of ten heights:

  | Coupling | 100 MHz | 300 MHz | 470 MHz | 600 MHz | 800 MHz | 970 MHz | 1100 MHz | 1300 MHz |
  |---|---|---|---|---|---|---|---|---|
  | DC | 1.4 | 1.3 | 1.2 | 1.2 | 1.7 | 3.4 | 4.5 | none |
  | AC | 1.4 | 1.3 | 1.2 | 1.2 | 2.7 | 3.4 | 4.5 | none |
  | HF | 3.6 | 1.3 | 0.6 | 0.6 | 0.5 | 0.4 | 0.4 | 0.3 |

- **HF is the one to take from about 400 MHz on:** it answers to half the height DC needs, at 1.1 GHz to a tenth, and its mark stays right.
- **Not below:** it has no hysteresis (§11.47), so noise makes a slow edge several, and with its count of four the trigger comes on falling edges as often as
  on rising ones: sine waves of 5 divisions from 5 to 50 MHz, at any level. From 70 MHz on all but a few, from 100 MHz on all came at the rising edge. The
  heights above fit one rule: the signal has to pass the level with 1 division/ns or more. Square waves with fast edges do that at any frequency.
- Not tried: channels 2 to 4, falling edges, Window and the SMART triggers at these frequencies.

## 11.57 Channel 4 up to 2.4 GHz, with a Racal 3271

A second generator: Racal 3271, a VXI module, 9 kHz to 2.4 GHz, −137 to +25 dBm, in an HP E1421A rack with an E1406A controller. `tools/racal3271.py` sets it and
reads every setting back; the tests take it as `racal,[USER@]COMPUTER[:ADDRESS]`. A rack's modules have secondary GPIB addresses, their logical address / 8:
here 3.3, the controller 3.0; `tools/gpib/ask.py` lists them. Plain cable on channel 4 at 50 Ω, 2 GS/s (2027-01-01, firmware 1231-1201).

- **The generator** (`tools/freqhp.py HOST CH GENERATOR levels`): its steps of 1 dB from −14 to −44 dBm are right within 0.3 dB, at 10 and 970 MHz. At 10 MHz the
  scope sees 0.1 to 0.4 dB less than it is set to. Its 470 MHz are within 1 ppm of the scope's clock.
- **Full bandwidth,** dB against 10 MHz, the cable's loss included:

  | V/div | 30 MHz | 100 MHz | 300 MHz | 470 MHz | 700 MHz | 970 MHz | 1100 MHz | 1200 MHz | 1300 MHz | 1450 MHz | 1600 MHz | 1800 MHz | 2050 MHz | 2400 MHz |
  |---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
  | 10 mV | −0.26 | −0.60 | −0.99 | −1.26 | −1.16 | −0.54 | −1.29 | −2.44 | −3.67 | −6.41 | −10.0 | −17.9 | −36.4 | −37.6 |
  | 50 mV | −0.25 | −0.59 | −0.99 | −1.25 | −1.04 | −0.87 | −1.70 | −2.86 | −4.11 | −6.93 | −11.0 | −19.6 | −38.6 | −40.0 |
  | 100 mV | −0.27 | −0.64 | −0.94 | −1.02 | −0.83 | −0.12 | −0.20 | −1.18 | −2.59 | −5.43 | −8.81 | −15.8 | −31.9 | −35.8 |

- All 30 frequencies of this run:

  ![The LC584's frequency response on channel 4 up to 2.4 GHz, at 10, 50 and 100 mV/div](../img/lc584_response_2400mhz.png)

- **3 dB less** at 1246 MHz (10 mV/div), 1212 MHz (50 mV/div), 1322 MHz (100 mV/div): as channel 1 with the other generator (§11.55), within 16 MHz where both
  were reached. Above it the response falls steeply: signals over 1.8 GHz are down by 16 dB and more. Above 1.2 GHz the generator's own level is good to 1.6 dB.
- **At 5 mV/div** 970 MHz are 3.1 dB down already: less bandwidth than at 10 mV/div.
- Not tried: the bandwidth limits on this channel, channels 2 and 3.

## 11.58 Filters and other things between two cables

`tools/filter584.py HOST CH GENERATOR cable FROM TO`, then `... NAME`: the frequency response of a filter, a cable, an attenuator or an amplifier with the Racal
3271 (§11.57) and a channel at 50 Ω, as a table and a picture, with the frequencies where it is 3, 20, 40 and 60 dB down.

- **Method:** the computer sets each frequency and the scope takes the height of just that sine, so noise and harmonics do not count. The cables alone are measured
  first and taken off. What is small is measured a second time at 5 mV/div, and more points go where the curve is steep. The generator has a sweep of its own
  (linear or logarithmic, 50 ms to 10 s a step, started by GPIB or a pulse) but no output that says where it is.
- **On the scope** (2027-01-01, channel 4, −14.5 dBm): the same cable measured again as if it were a filter is flat within 0.06 dB from 1 to 1200 MHz. The
  floor is at −71 dB there.
- **Warm up first.** Some minutes after the rack was switched on the level rose by 0.5 dB within the two runs, and the cable seemed to let through +0.05 to
  +0.27 dB. 45 minutes later the cable run was again what it had been in the afternoon, mostly within 0.02 dB, and the same cable came out at −0.02 to +0.07 dB,
  but up to +0.18 dB around 720 MHz. Those are points between two frequencies of the cable run, which lie 80 MHz apart there: too far for what the cable
  itself does [likely]. Above 600 MHz count with 0.2 dB, or give a narrower range.
- **Simulated filters** (low-pass, high-pass, band-pass 2 MHz wide, notch): right within 0.15 dB down to −40 dB, within 0.65 dB down to −60 dB.
- Both sides are 50 Ω: a filter made for another impedance needs matching. A narrow filter needs a narrow range, or the first 60 points can miss it.
- Not tried: a real filter. No phase: that needs a second channel as the reference.
