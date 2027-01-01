#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
for name in phy194 utmi194 hs243 photo243 reset_time243 ss243 stock243; do
  src="hes/usb/test-$name.cpp"
  xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined "$src" -o "$out/$name"
  "$out/$name"
  xcrun clang++ -std=c++17 -target arm64e-apple-macos15 -fno-exceptions -fno-rtti -Wall -Wextra -Werror -c "$src" -o "$out/$name.o"
  echo "$name host and arm64e OK"
done
