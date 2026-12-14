#!/bin/sh
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Only the host build sees these include placeholders. Fakes live in host.cpp.
mkdir "$tmp/driver"
touch "$tmp/Arduino.h" "$tmp/driver/twai.h" "$tmp/esp_wifi.h" "$tmp/esp_bt.h" "$tmp/WiFi.h"
"${CXX:-c++}" -std=c++11 -Wall -Wextra -Wformat-security -Werror -I"$tmp" host.cpp -o "$tmp/test"
# Fresh process per case resets the sketch's static loop state.
cases=$("$tmp/test" --list)
test -n "$cases"
for test in $cases
do
    "$tmp/test" "$test"
    echo "PASS $test"
done
