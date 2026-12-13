#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"

echo "========================================================"
echo "  CAREERSYNC NATIVE C++ BACKEND SERVER (macOS)"
echo "========================================================"
echo ""

NEED_BUILD=0
if [ ! -f "./careersync" ]; then
  NEED_BUILD=1
elif [ -n "$(find src include -type f \( -name '*.cpp' -o -name '*.h' \) -newer ./careersync 2>/dev/null)" ]; then
  NEED_BUILD=1
fi

if [ "$NEED_BUILD" -eq 1 ]; then
  echo "[*] Source changes detected or ./careersync missing. Compiling now..."
  ./build.sh
  echo ""
fi

echo "[*] Opening CareerSync Web UI at http://localhost:8080/ in your default browser..."
(sleep 1 && open "http://localhost:8080") >/dev/null 2>&1 &

echo "[*] Launching C++ HTTP Server on http://localhost:8080/"
echo "    Keep this terminal open while using the web application! (Ctrl+C to stop)"
echo ""
exec ./careersync --server 8080
