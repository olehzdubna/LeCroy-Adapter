# Front-panel link captures (sigrok .sr)

Decoders for logic-analyser captures of the J2 front-panel link (doc 16 §2). The channel order is the one in
`fp2-1.sr`:
- D0 `-FPCP`, D1 `-CPFP`, D2 `-FPRT`, D3 `-RESET`;
- D4 `-SCKD`, D5 SDRD, D6 SDWD, D7 `-SFPR`.

- `python3 fpdecode.py capture.sr [rise|fall] [n]`: handshake edges and bytes (SDWD/SDRD sampled on the
  `-SCKD` edge while `-SFPR` is low).
- `python3 fpframes.py capture.sr [rise|fall] [max] [start ms]`: one line per `-SFPR` transaction: CPU → panel
  bytes, panel → CPU bytes, handshake edges.

Captures: the author's archive (not published). Run with `python3 -I` from a directory of your own.
