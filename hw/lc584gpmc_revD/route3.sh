#!/bin/bash
# Pass 3: rip-up allowed (copper unlocked) on the pass-2 result; SES import replaces all copper.
set -e
cd "$(dirname "$0")"
KPY=${KPY:-python3}; K=${KICAD_CLI:-kicad-cli}      # KiCad 10: kicad-cli, and a python that imports pcbnew
FR=${FREEROUTING:-java -jar freerouting-2.4.1.jar}
IN=${1:-route/lc584gpmc_r2.kicad_pcb}; DRC=${2:-route/drc_r2.json}; TT=${3:-30}
$KPY route_pass3.py $IN $DRC route/p3.kicad_pcb route/p3.dsn | grep -E "removed|dsn"
$FR -de route/p3.dsn -do route/p3.ses --router.max_passes=$TT --router.optimizer.max_passes=3 --gui.enabled=false --api_server.enabled=false \
    --profile.allow_telemetry=false > route/fr3.log 2>&1 || true
cp route/p3.kicad_pcb route/lc584gpmc_r3.kicad_pcb; cp lc584gpmc.kicad_pro route/lc584gpmc_r3.kicad_pro
$KPY -c "import pcbnew; b=pcbnew.LoadBoard('route/lc584gpmc_r3.kicad_pcb'); pcbnew.ImportSpecctraSES(b,'route/p3.ses'); b.Save('route/lc584gpmc_r3.kicad_pcb')"
$K pcb drc --format json --severity-all --refill-zones --save-board -o route/drc_r3.json route/lc584gpmc_r3.kicad_pcb | grep -i found || true
echo ROUTE3_DONE
