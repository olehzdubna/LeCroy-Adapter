"""BOM from circuit.py -> bom.csv (grouped, with Digi-Key part numbers).
Digi-Key data: availability check 2026-10-23, rev D additions 2026-10-25 (digikey.com.mx product pages; same warehouse
as digikey.com)."""
import csv, os
import circuit as C

HERE = os.path.dirname(os.path.abspath(__file__))
NOTES = {'R15': 'fit for LC584 only (HBCKC to J1 B31); leave off for 9314 (B31 = VCT battery rail) and 9374 (B31 unused)'}
groups = {}
for p in C.parts:
    key = (p['value'], p.get('mpn', ''), p.get('dk', ''), p['fp'].split(':')[1], bool(p.get('dnp')), NOTES.get(p['ref'], ''))
    groups.setdefault(key, []).append(p['ref'])
def refkey(r):
    pre = r.rstrip('0123456789'); return (pre, int(r[len(pre):]))
rows = []
for (value, mpn, dk, fp, dnp, note), refs in groups.items():
    refs.sort(key=refkey)
    n = 2 * len(refs) if value == 'BEAGLEBONE_BLACK' else len(refs)      # J7 = two 2x23 headers
    rows.append(dict(qty=0 if dnp else n, refs=' '.join(refs), value=value, footprint=fp, mpn=mpn, digikey=dk,
                     note='DNP' if dnp else note))
rows.sort(key=lambda r: refkey(r['refs'].split()[0]))
extra = [dict(qty=1, refs='-', value='CR2032 cell with wire leads', footprint='-', mpn='any CR2032 with leads', digikey='', note='for J8, crimp to PHR-2, red = pin 1'),
         dict(qty=1, refs='-', value='JST PH housing 2p', footprint='-', mpn='JST PHR-2', digikey='455-1165-ND', note='mates J8'),
         dict(qty=2, refs='-', value='JST PH crimp contact', footprint='-', mpn='JST SPH-002T-P0.5S', digikey='455-1127-1-ND', note='24-30 AWG, cut tape of 455-1127TR-ND'),
         dict(qty=4, refs='-', value='M3 standoff, F-F', footprint='-', mpn='length = BBB header stack height [verify, ~11 mm]',
              digikey='', note='BBB to board, at the J7 holes M1-M4'),
         dict(qty=1, refs='-', value='BeagleBone Black', footprint='-', mpn='BBB rev C', digikey='', note='host, below the board')]
with open(os.path.join(HERE, 'bom.csv'), 'w', newline='') as f:
    w = csv.DictWriter(f, fieldnames=['qty', 'refs', 'value', 'footprint', 'mpn', 'digikey', 'note'])
    w.writeheader(); w.writerows(rows + extra)
print(len(rows), 'lines,', sum(r['qty'] for r in rows), 'placed parts')
for r in rows:
    if not r['digikey'] and r['note'] != 'DNP': print('no Digi-Key PN:', r['refs'][:30], r['value'], r['mpn'])
