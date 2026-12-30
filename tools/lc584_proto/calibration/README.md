# Saved copies of the scopes' calibration files

One directory per copy, named by the date it was taken from the adapter's µSD card (`/sd/`).

| Copy | Scope | Format | Size | MD5 |
|---|---|---|---|---|
| `2026-12-22/cal584.bin` | LC584 | 3 | 5268 bytes | `ace35652a2a1a829c15df90010d2d29a` |
| `2026-12-24/cal584.bin` | LC584 | 4 | 5764 bytes | `f63adc082e343b11a07aefb3959a1d17` |
| `2026-12-30/cal584.bin` | LC584 | 7 | 5988 bytes | `062c4539b992f325d0db7e5f79c35f82` |
| `2026-12-30b/cal584.bin` | LC584 | 8 | 6044 bytes | `4a92d86725dfa4238c02dbb4e1f1e8b2` |
| `2026-12-22/cal93.bin` | 9304 | 1 | 668 bytes | `64ac34030299c219df67a2c08094dda6` |
| `2026-12-22/cal9374.bin` | 9374 | 2 | 776 bytes | `e03c85a13c748753c084708329d0c837` |

Each file has a checksum, which the firmware tests when it loads the file:

- `cal584.bin`: the V/div table (gain, zero and codes per division), the ADC trims and the VAR knots of all four inputs
  (`lc584_cal_pack()` in `sw/model/lc584.c`, docs/12 §11.14–11.20); format 4 also the interleave sets. The 2026-12-24
  copy is from just before the trigger levels (format 5, docs/12 §11.30); firmware older than that needs it.
  The 2026-12-30 copy has the trigger levels and the 50 Ω and Grounded data too (format 7, docs/12 §11.41); it needs
  firmware 1230-1130 or later, and is the one for firmware before 1230-1453. 2026-12-30b is the one in use, from the same
  day: also the trigger mark's times (format 8, docs/12 §11.44).
- `cal93.bin`: the 9304's trigger threshold lines and V/div table (`m93xx_cal_pack()`, docs/18 part 8).
- `cal9374.bin`: the 9374's V/div table with the G codes, and the trigger threshold lines (`m937x_cal_pack()`,
  docs/19 §2.16–2.23).

The values belong to **one instrument each**, its front ends and ADCs: another scope of the same model needs its own
calibration.

To put a copy back on the BBB at HOST:

    python3 tools/bbbcmd.py HOST "sd mount"
    curl -T tools/lc584_proto/calibration/2026-12-30b/cal584.bin ftp://HOST/sd/cal584.bin

The other two go back the same way under their own names. `lc584 init`, `init9304` and `init9374` load their file at the
next start ("calibration loaded from /sd/...").
