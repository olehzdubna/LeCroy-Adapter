# Saved copies of the LC584's calibration file

One directory per copy, named by the date it was taken from the adapter's µSD card (`/sd/cal584.bin`).

| Copy | Format | Size | MD5 |
|---|---|---|---|
| `2026-12-22/cal584.bin` | 3 | 5268 bytes | `ace35652a2a1a829c15df90010d2d29a` |

The file holds the V/div table (gain, zero and codes per division), the ADC trims and the VAR knots of all four inputs
(`lc584_cal_pack()` in `sw/model/lc584.c`, docs/12 §11.14–11.20), with a checksum. The values belong to **one
instrument**, its front ends and ADCs: another LC584 needs its own calibration.

To put a copy back on the BBB at HOST:

    python3 tools/bbbcmd.py HOST "sd mount"
    curl -T tools/lc584_proto/calibration/2026-12-22/cal584.bin ftp://HOST/sd/cal584.bin

`lc584 init` loads it at the next start ("calibration loaded from /sd/cal584.bin").
