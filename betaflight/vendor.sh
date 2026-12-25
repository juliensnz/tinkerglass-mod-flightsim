#!/bin/bash
# Copies what the sim uses of Betaflight, unchanged, from a checkout of it: vendor.sh <checkout>
set -e
from=$(cd "$1" && pwd); cd "$(dirname "$0")"
parts="flight/pid flight/pid_init flight/mixer flight/mixer_init flight/imu flight/dyn_notch_filter fc/rc
  fc/controlrate_profile fc/runtime_config sensors/gyro sensors/gyro_init sensors/boardalignment common/filter common/maths
  common/vector common/sdft common/sensor_alignment pg/pg pg/rx pg/motor pg/dyn_notch pg/gyrodev
  drivers/accgyro/accgyro_virtual config/feature config/simplified_tuning"
rm -rf src; mkdir -p src
for p in $parts; do echo "$from/src/main/$p.c"; done > src/.list
for f in fc.c $(cat src/.list); do
  cc -MM -std=gnu11 -D_GNU_SOURCE -Iport -I"$from/src/main" -I"$from/src/platform/SIMULATOR" "$f"
done | tr ' \\' '\n\n' | grep "^$from" | sort -u >> src/.list
sort -u src/.list | while read -r f; do r=${f#"$from"/src/}; mkdir -p "src/$(dirname "$r")"; cp "$f" "src/$r"; done
rm src/.list
cp "$from/LICENSE" LICENSE
git -C "$from" log -1 --format='Betaflight %H' > VERSION
