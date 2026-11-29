#!/bin/sh
set -eu
cd "$(dirname "$0")"
exec sh build.sh --frozen-java --resource-worker-idle60 --audio-worker-idle60 \
  --input-edge-idle60 --hidden-canvas-idle60 --canvas-yield-deadline60 --offline-connect-retry60 \
  --zero-sleep-deadline60 --loader-retry60 --compact-small-monospace --canvas-deadline-wait60 \
  --guarded-clock-yield60 --elapsed-yield60 --array-period-poll60 --tight-field-clock60 \
  --deadline-yield60 --published-clock60 --palette-lookup60 "$@"
