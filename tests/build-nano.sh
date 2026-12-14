#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
log=$(mktemp)
trap 'rm -f "$log"' EXIT
arduino-cli compile --jobs 2 --no-color --fqbn arduino:esp32:nano_nora \
  'Code/Arduino Code/seat_manual_control' | tee "$log"

if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
  {
    echo '### Arduino Nano ESP32'
    echo
    grep '^Sketch uses ' "$log"
    echo
    grep '^Global variables use ' "$log"
  } >> "$GITHUB_STEP_SUMMARY"
fi
