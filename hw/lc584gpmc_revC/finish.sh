#!/bin/bash
# Finish a Freerouting result: grid finisher, rip-up around pads it cannot leave (up to 3 rounds), F/B GND pours, DRC.
# usage: finish.sh in.kicad_pcb   -> lc584gpmc.kicad_pcb
set -e
cd "$(dirname "$0")"
KPY=${KPY:-python3}; K=${KICAD_CLI:-kicad-cli}      # KiCad 10: kicad-cli, and a python that imports pcbnew
cp $1 route/fin0.kicad_pcb; cur=route/fin0.kicad_pcb; first=""
for round in 1 2 3 4; do
  cp lc584gpmc.kicad_pro ${cur%.kicad_pcb}.kicad_pro
  $K pcb drc --format json --severity-error --refill-zones -o route/fin_drc.json $cur | grep -i unconnected
  python3 -c "import json,sys; sys.exit(0 if json.load(open('route/fin_drc.json'))['unconnected_items'] else 1)" || break
  $KPY finish_export.py $cur route/fin_drc.json route/fin.json | grep -v Debug
  python3 finish_route.py route/fin.json route/fin_out.json "$first"
  $KPY finish_apply.py $cur route/fin_out.json route/fin$round.kicad_pcb | grep added
  cur=route/fin$round.kicad_pcb
  if [ "$(cat route/fin_out.json.failed)" != "[]" ] && [ $round -lt 4 ]; then
    first=$(python3 -c "import json; print(','.join(f['net'] for f in json.load(open('route/fin_out.json.failed'))))")
    ripped=$($KPY ripup.py $cur route/fin_out.json.failed route/fin${round}r.kicad_pcb 2>route/ripup.log | tail -1)
    grep ripped route/ripup.log; echo "rip-up around $first: $ripped"
    first="$first,$ripped"; cur=route/fin${round}r.kicad_pcb
  fi
done
$KPY pour.py $cur lc584gpmc.kicad_pcb | grep -v Debug
$K pcb drc --format json --severity-all --refill-zones -o route/drc.json lc584gpmc.kicad_pcb | grep -i found || true
