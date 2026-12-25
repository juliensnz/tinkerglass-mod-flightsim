#!/bin/bash
# Builds the mod and loads it into the goggles' RAM: their UI starts anew, a restart brings back what was installed.
set -euo pipefail
. "$(dirname "$0")/env.sh"; cd "$root"
export GITHUB_TOKEN=${GITHUB_TOKEN:-$(gh auth token)}
./tg dev build --experimental | grep -E "flightsim|warning" || true
hash=$(./tg dev push flightsim --allow-untrusted --preview 2>&1 | grep -o 'confirm=[0-9a-f]*' | head -1) || { echo "no preview: ./tg dev push flightsim --allow-untrusted --preview says why" >&2; exit 1; }
./tg dev push flightsim --allow-untrusted "--$hash"
