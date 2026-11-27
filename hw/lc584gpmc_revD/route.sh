#!/bin/bash
# Routing flow: placed board -> 2 Freerouting passes (DSN -> route -> SES import -> merge) -> grid finisher for what
# Freerouting leaves open -> F/B GND pours -> DRC -> lc584gpmc.kicad_pcb
# usage: route.sh [placed.kicad_pcb] [passes1] [passes2]
set -e
cd "$(dirname "$0")"
KPY=${KPY:-python3}; K=${KICAD_CLI:-kicad-cli}      # KiCad 10: kicad-cli, and a python that imports pcbnew
FR=${FREEROUTING:-java -jar freerouting-2.4.1.jar}
IN=${1:-lc584gpmc_placed.kicad_pcb}; T1=${2:-60}; T2=${3:-40}
mkdir -p route; cur=$IN
for pass in 1 2; do
  $KPY route_prep.py $cur route/p$pass.kicad_pcb route/p$pass.dsn | grep dsn
  TT=$T1; [ $pass = 2 ] && TT=$T2
  $FR -de route/p$pass.dsn -do route/p$pass.ses --router.max_passes=$TT --router.optimizer.max_passes=3 --gui.enabled=false --api_server.enabled=false \
      --profile.allow_telemetry=false > route/fr$pass.log 2>&1 || true
  cp $cur route/r$pass.kicad_pcb; cp lc584gpmc.kicad_pro route/r$pass.kicad_pro
  $KPY -c "import pcbnew; b=pcbnew.LoadBoard('route/r$pass.kicad_pcb'); pcbnew.ImportSpecctraSES(b,'route/p$pass.ses'); b.Save('route/r$pass.kicad_pcb')"
  $KPY merge_routes.py $cur route/r$pass.kicad_pcb route/lc584gpmc_r$pass.kicad_pcb | grep merged
  cur=route/lc584gpmc_r$pass.kicad_pcb
done
cp lc584gpmc.kicad_pro route/lc584gpmc_r2.kicad_pro
./finish.sh $cur
echo ROUTE_DONE
