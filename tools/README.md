# Tools

Python 3; the ones with sine fits need numpy. `HOST` is the adapter: its own address on a LAN, or 127.0.0.1 with `sw/install/scope.sh run`, which stops the
scope's screen meanwhile. Each script's first lines say what it does, what it needs and how it leaves the scope.

**After a firmware change:** `sw/install/scope.sh run tools/check584.py 127.0.0.1` runs the tests below in one go; `check584.py --list` says what each
one needs.

**After a change to the screen that should not change what it does:** `guiwalk.py OLD NEW` takes two builds on the PC through the same keys and compares the
commands they send to a stand-in adapter. No scope needed.

| Group | Scripts |
|---|---|
| **Clients** | `bbbcmd.py` (commands), `wavecat.py` (frames): command line and modules for all others |
| **Tests, CAL output on BNC 1** | `record584`, `use584`, `cross584`, `seq584`, `ris584`, `burst584`, `smart584`, `runt584`, `slew584`; `peak584` takes any signal |
| **Tests, CAL output on any BNC** | `hold584`, `tcpl584`, `window584`, `overview584`, `fast584`, `late584` (without `--set`) |
| **Tests without the CAL cable** | `line584` (mains), `zero584` (open inputs; it sets them to 50 ohm) |
| **Tests with the Rigol generator** | `gen584`, `freq584`, `demod584`, `ext584` (both outputs), `auto584` (AUTO SETUP; works on the screen itself, so not in `check584`) |
| **At 50 ohm, HP 8657B or Racal 3271** | `freqhp` (the scope's response), `hfhp` (the trigger at high frequencies), `filter584` (a filter's response) |
| **Measurements without a verdict** | `calbnc584`, `slowtb584`, `roll584`, `longrec584`, `var584`, `level584`, `lag584`, `probe584` (AP020 probe) |
| **Calibration: these change the scope's tables** | `ilvcal584` (`--save`), `late584 --set`, `lz584 --set`; `lc584_proto/` has the gain calibration and copies of the results |
| **Generators** | `dg900.py` (Rigol, USB), `hp8657.py`, `racal3271.py` (GPIB, `gpib/`), `dgmod/` (modulated carriers, by hand); shared: `rfgen.py`, `sine584.py` |
| **Answered their question** | `edge584` (docs/12 §11.29), `wavetrig584` (the software trigger of before §11.23; it does not switch the hardware trigger off) |
| **LC584 before the adapter** | `lc584_test/` (floppy boot, serial monitor), `unlzss.py`, the Ghidra scripts `*.java` |
| **93xx** | `fp_capture/` (front-panel captures), `cal9374_dump.py`, `pal_*.py`, `gal16v8_dis.py`, `clefff_sim.py` |
| **Font** | `font/mkfont.py` makes the fonts in `sw/ui/` |

Edge finders look alike in these scripts, but they are not: `smart584` and `lag584` give trigger minus edge, `late584` and `fast584` edge minus trigger.
