"""LCSC BOM: bom.csv -> bom_lcsc.csv (LCSC / JLCPCB part numbers, columns JLCPCB's BOM upload understands).
LCSC map checked 2026-10-25 (rev D additions 2026-11-26) against the JLCPCB parts library (same C-numbers as lcsc.com). Where the Digi-Key part
has no LCSC stock, a pin- and footprint-compatible substitute is used and the note says so.
python3 bom_lcsc.py [--stock]  (--stock re-reads the live stock from jlcpcb.com)"""
import csv, json, os, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
# Digi-Key BOM mpn -> (LCSC C-number, LCSC MPN, note)
LCSC = {
    'Yageo CC0603KRX7R9BB104':          ('C14663', 'Yageo CC0603KRX7R9BB104', ''),
    'KEMET T520V107M010ATE050':         ('C122321', 'KEMET T495D107K010ATE100', 'substitute: T520V not stocked; D case 7343-31 fits '
                                         'the same pads, 3.1 mm tall instead of 1.9 mm, ESR 100 mOhm'),
    'Murata GRM21BR61E106MA73K':        ('C15850', 'Samsung CL21A106KAYNNNE', 'substitute: same 10 uF 25 V X5R 0805'),
    'Littelfuse SMBJ5.0A':              ('C61069', 'Vishay SMBJ5.0A-E3/52', 'substitute: same SMBJ5.0A, Vishay'),
    'Lite-On LTST-C191KGKT':            ('C125098', 'Lite-On LTST-C191KGKT', ''),
    'Lite-On LTST-C191KRKT':            ('C125099', 'Lite-On LTST-C191KRKT', ''),
    'Littelfuse 1812L200/16DR':         ('C439873', 'Littelfuse 1812L200/16DR', ''),
    'Littelfuse 1206L050YR':            ('C163512', 'Littelfuse 1206L050YR', ''),
    'Harting 09031966921':              ('C193885', 'Harting 09031966921', ''),
    '3M N2520-5002-RB':                 ('C5156671', 'ZHOURI DC3-2.54-20PAL', 'substitute: 3M part 1 in stock; same 2x10 2.54 mm '
                                         'right-angle shrouded header (45 in stock 2026-11-26), check the footprint against its drawing'),
    '2x 2x23 male header, 2.54 mm (user stock; e.g. Samtec TSW-123-07-G-D)':
                                        ('', 'Samtec TSW-123-07-G-D', 'user stock; LCSC has none in stock (2026-11-26), '
                                         'Digi-Key 612-TSW-123-07-G-D-ND'),
    'JST B2B-PH-K-S':                   ('C131337', 'JST B2B-PH-K-S(LF)(SN)', ''),
    'Panasonic ERJ-3EKF1002V':          ('C191124', 'Panasonic ERJ-3EKF1002V', ''),
    'Panasonic ERJ-3EKF4701V':          ('C192166', 'Panasonic ERJ-3EKF4701V', ''),
    'Panasonic ERJ-3EKF33R0V':          ('C403166', 'Panasonic ERJ-3EKF33R0V', ''),
    'Panasonic ERJ-3EKF1001V':          ('C118155', 'Panasonic ERJ-3EKF1001V', ''),
    'Bourns CAY16-330J4LF':             ('C840641', 'Bourns CAY16-330J4LF', ''),
    'Bourns CAY16-103J4LF':             ('C784821', 'Bourns CAY16-103J4LF', ''),
    'Bourns CAY16-102J4LF':             ('C784824', 'Bourns CAY16-102J4LF', ''),
    'TI SN74AHCT573PWR':                ('C141311', 'TI SN74AHCT573PWR', ''),
    'TI SN74AHCT574PWR':                ('C2677834', 'Toshiba 74VHCT574AFT', 'substitute: TI part 0 stock; VHCT = same TTL inputs '
                                         'and speed as AHCT, TSSOP-20 4.4 mm, same pinout'),
    'TI SN74LVC245APW':                 ('C7848', 'TI SN74LVC245APWR', 'reel version of the same part'),
    'TI SN74LVC244APW':                 ('C7668', 'TI SN74LVC244APWR', 'reel version of the same part'),
    'TI SN74AHCT541PWR':                ('C50989', 'TI SN74AHCT541PWR', ''),
    'TI SN74HC175PWR':                  ('C546669', 'Nexperia 74HC175PW,118', 'substitute: TI part only 20 in stock; same HC part'),
    'TI SN74HC4040PWR':                 ('C2682105', 'TI SN74HC4040PWR', ''),
    'TI CD74AC153PWR':                  ('C49259341', 'TI CD74AC153PWR', ''),                     # rev D, 2026-11-26: 230 in stock
    'TI CD74AC175M96':                  ('C8180', 'TI CD74AC175M96', 'only 17 in stock (2026-11-26)'),
    'Panasonic ERJ-3GEY0R00V':          ('C122704', 'Panasonic ERJ-3GEY0R00V', ''),
    'TI SN74AHCT74PWR':                 ('C554714', 'Nexperia 74AHCT74PW,118', 'substitute: TI part only 2 in stock; same AHCT part'),
    'TI SN74AHCT139PWR':                ('C8102', 'TI SN74AHCT139PWR', ''),
    'TI SN74AHCT08PWR':                 ('C155175', 'TI SN74AHCT08PWR', ''),
    'TI SN74AHCT02PWR':                 ('C463798', 'onsemi MC74ACT02DTR2G', 'substitute: no AHCT02 stocked; ACT = TTL inputs '
                                         '(needed for the 3.3 V GPMC inputs), faster, TSSOP-14 4.4 mm'),
    'TI SN74AHCT32PWR':                 ('C554657', 'Nexperia 74AHCT32PW-Q100J', 'substitute: TI part 0 stock; same AHCT part, '
                                         'automotive grade'),
    'TI SN74AHCT04PWR':                 ('C8190', 'TI SN74AHCT04PWR', ''),
    'TI SN74LVC1G11DBVR':               ('C22046', 'TI SN74LVC1G11DBVR', ''),
    'Analog Devices DS3231SN#':         ('C722469', 'Analog Devices DS3231SN#', ''),
    'Microchip 24LC256-I/SN':           ('C411625', 'Microchip 24LC256-I/SN', ''),
    'ECS ECS-3225MV-160-BN-TR3':        ('C2451111', 'ECS ECS-2333-160-BN-TR', 'substitute: ECS-3225MV 0 stock; 3.3 V HCMOS '
                                         '3.2x2.5 mm, pin 1 tri-state (high/open = run), 2 GND, 3 out, 4 VDD as before'),
    'JST PHR-2':                        ('C157955', 'JST PHR-2', ''),
    'JST SPH-002T-P0.5S':               ('C111515', 'JST SPH-002T-P0.5S', ''),
}
URL = 'https://jlcpcb.com/api/overseas-pcb-order/v1/shoppingCart/smtGood/selectSmtComponentList'

def stock(code):
    r = urllib.request.Request(URL, json.dumps({'keyword': code, 'currentPage': 1, 'pageSize': 5}).encode(),
                               {'Content-Type': 'application/json', 'User-Agent': 'Mozilla/5.0'})
    for it in (json.load(urllib.request.urlopen(r, timeout=30)).get('data') or {}).get('componentPageInfo', {}).get('list') or []:
        if it['componentCode'] == code:
            return it['stockCount'], {'base': 'basic'}.get(it['componentLibraryType'], 'extended')
    return '', ''

rows = []
for r in csv.DictReader(open(os.path.join(HERE, 'bom.csv'))):
    if r['mpn'] not in LCSC:
        continue                                   # CR2032, standoffs, BBB: not LCSC items
    code, mpn, note = LCSC[r['mpn']]
    note = '; '.join(x for x in (r['note'], note) if x)
    rows.append({'Comment': r['value'], 'Designator': ','.join(r['refs'].split()) if r['refs'] != '-' else '',
                 'Footprint': r['footprint'] if r['footprint'] != '-' else '', 'LCSC Part #': code, 'Quantity': r['qty'],
                 'Manufacturer Part': mpn, 'Stock': '', 'Library': '', 'Note': note})
if '--stock' in sys.argv:
    for row in rows:
        if row['LCSC Part #']:
            row['Stock'], row['Library'] = stock(row['LCSC Part #']); time.sleep(0.3)
with open(os.path.join(HERE, 'bom_lcsc.csv'), 'w', newline='') as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0]))
    w.writeheader(); w.writerows(rows)
print(len(rows), 'lines')
for row in rows:
    if not row['LCSC Part #'] or (row['Stock'] != '' and int(row['Stock']) < int(row['Quantity'])):
        print('check:', row['Designator'][:20], row['Manufacturer Part'], row['Stock'])
