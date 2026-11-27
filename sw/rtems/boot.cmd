echo "== RTEMS boot (LC584/93xx adapter, docs/17) =="
load ${devtype} ${devnum}:${distro_bootpart} 0x82000000 rtems.img
load ${devtype} ${devnum}:${distro_bootpart} 0x88000000 am335x-boneblack.dtb
bootm 0x82000000 - 0x88000000
