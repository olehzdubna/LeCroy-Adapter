"""Run KiCad ERC and compare KiCad's exported netlist with circuit.nets() (pin sets per net)."""
import os, re, json, subprocess, tempfile
import circuit as C
from schlib import parse, find, unq

HERE = os.path.dirname(os.path.abspath(__file__))
KC = os.environ.get('KICAD_CLI', 'kicad-cli')

def kicad_nets(path):
    tree = parse(open(path).read())
    nets = {}
    for n in find(find(tree, 'nets')[0], 'net'):
        name = unq(find(n, 'name')[0][1])
        nets[name] = {f"{unq(find(x, 'ref')[0][1])}.{unq(find(x, 'pin')[0][1])}" for x in find(n, 'node')}
    return nets

def main():
    tmp = tempfile.mkdtemp()
    sch = os.path.join(HERE, 'lc584gpmc.kicad_sch')
    subprocess.run([KC, 'sch', 'erc', '--format', 'json', '--severity-all', '-o', os.path.join(HERE, 'erc.json'), sch],
                   capture_output=True)
    erc = json.load(open(os.path.join(HERE, 'erc.json')))
    viol = [(s['path'] if 'path' in s else sh.get('path'), v) for sh in erc['sheets'] for v in sh['violations'] for s in [sh]]
    kinds = {}
    for path, v in viol: kinds.setdefault((v['severity'], v['type']), []).append((path, v['description'], v['items'][0]['description'] if v['items'] else ''))
    print('ERC:', len(viol), 'violations')
    for k, lst in sorted(kinds.items()):
        print(f'  {k[0]} {k[1]}: {len(lst)}')
        for x in lst[:4]: print('     ', x)
    net = os.path.join(tmp, 'net.txt')
    subprocess.run([KC, 'sch', 'export', 'netlist', '--format', 'kicadsexpr', '-o', net, sch], capture_output=True)
    kn = kicad_nets(net)
    want = {frozenset(v) for v in C.nets().values() if len(v) > 1}
    have_by_pins = {}
    for name, pins in kn.items():
        pins = {p for p in pins if not p.startswith('#')}
        if len(pins) > 1: have_by_pins[frozenset(pins)] = name
    have = set(have_by_pins)
    single = [n for n, v in C.nets().items() if len(v) == 1]
    miss = want - have; extra = have - want
    print('netlist:', len(want), 'nets wanted,', len(have), 'in KiCad;', 'IDENTICAL' if not miss and not extra else 'DIFFERENT')
    names = {frozenset(v): n for n, v in C.nets().items()}
    for m in list(miss)[:10]: print('   missing', names.get(m), sorted(m)[:6])
    for e in list(extra)[:10]: print('   extra  ', have_by_pins[e], sorted(e)[:6])
    bad_names = [(names[s], have_by_pins[s]) for s in want & have if have_by_pins[s].split('/')[-1] != names[s]]
    if bad_names: print('   net names differ:', bad_names[:8])

if __name__ == '__main__':
    main()
