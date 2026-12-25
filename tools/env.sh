# For the other tools: $here is the mod, $root the tinkerglass checkout around it, $data and $conf the mod's on the goggles
here=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd); root=$(cd "$here/../.." && pwd)
[ -x "$root/tg" ] || { echo "$here is not in a tinkerglass checkout's mods-external/" >&2; exit 1; }
data=/data/tinkerglass/data/flightsim
conf=/data/tinkerglass/config/flightsim.conf
ndk_cc() {
  local n=${ANDROID_NDK_HOME:-$(ls -d "$HOME"/Library/Android/sdk/ndk/* "$HOME"/Android/Sdk/ndk/* 2>/dev/null | sort -V | tail -1)}
  ls "$n"/toolchains/llvm/prebuilt/*/bin/aarch64-linux-android29-clang | head -1
}
