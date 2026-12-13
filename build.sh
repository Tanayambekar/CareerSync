#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"

echo "==================================================="
echo "Compiling CareerSync with C++ Web Backend (C++14)..."
echo "==================================================="

g++ -std=c++14 -O2 -Wall -Iinclude src/*.cpp -o careersync

echo ""
echo "[OK] Built ./careersync"
