# For the tools that draw on this computer: $here is the mod, $root the tinkerglass checkout around it. That may be further
# up, as in a git worktree of the mod: these only need its sources, while what env.sh is for would take the wrong mod there
here=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd); root=$(cd "$here/../.." && pwd)
while [ ! -f "$root/device/lib/ui/ui.c" ] && [ "$root" != / ]; do root=$(dirname "$root"); done
[ -f "$root/device/lib/ui/ui.c" ] || { echo "$here is not in a tinkerglass checkout's mods-external/" >&2; exit 1; }
# host_cc <source> <program>: something that draws with the app's own code, on this computer
host_cc() {
  local mac=() bf="$here/betaflight"; [ "$(uname)" = Darwin ] && mac=(-D_DARWIN_C_SOURCE -Dst_mtim=st_mtimespec)
  cc -O2 -w -std=gnu11 -D_GNU_SOURCE ${mac[@]+"${mac[@]}"} -DTG_HOST -I"$root/device/sdk" -I"$root/device/runtime/common" -I"$root/device/lib/ui" \
    -I"$here/gen" -I"$bf/port" -I"$bf/src/main" -I"$bf/src/platform/SIMULATOR" \
    "$1" $(ls "$here"/src/*.c | grep -v /main.c) "$bf/fc.c" "$bf"/src/main/{common,config,fc,flight,pg}/*.c \
    "$bf"/src/main/drivers/accgyro/*.c "$bf"/src/main/sensors/{boardalignment,gyro,gyro_init}.c \
    "$root"/device/lib/ui/{ui,draw}.c "$root/device/runtime/common/tgc.c" -lm -lpthread -o "$2"
}
