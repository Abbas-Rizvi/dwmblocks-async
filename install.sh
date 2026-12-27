#!/usr/bin/env bash
set -euo pipefail

BASE_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BIN_DIR="$BASE_DIR/functions/bin"
SCRIPT_DIR="$BIN_DIR/scripts"

echo "[1/4] Checking Arch dependencies..."
DEPS=(base-devel libx11 libxft pkgconf playerctl)
MISSING=()
for pkg in "${DEPS[@]}"; do
    pacman -Qi "$pkg" >/dev/null 2>&1 || MISSING+=("$pkg")
done
if [ "${#MISSING[@]}" -gt 0 ]; then
    sudo pacman -S --needed --noconfirm "${MISSING[@]}"
fi

echo "[2/4] Compiling all C popups..."
X_FLAGS=$(pkg-config --cflags --libs x11 xft)
for src in "$BIN_DIR"/*-popup.c; do
    [ -f "$src" ] || continue
    out="${src%.c}"
    echo "  -> $(basename "$out")"
    if [[ "$src" == *"gpu-popup.c" ]]; then
        gcc -O3 -s -Wall -o "$out" "$src" -ldl $X_FLAGS
    else
        gcc -O3 -s -Wall -o "$out" "$src" $X_FLAGS
    fi
done

echo "[3/4] Setting script permissions..."
chmod +x "$SCRIPT_DIR"/*

echo "[4/4] Building and restarting dwmblocks..."
cd "$BASE_DIR"
sudo make clean install

pkill -x dwmblocks 2>/dev/null || true
pkill -9 -f "$BIN_DIR/.*-popup" 2>/dev/null || true
rm -f /tmp/dwm-*-popup.pid
setsid -f dwmblocks >/dev/null 2>&1 </dev/null

echo "Done! dwmblocks and all C popups are built and running."
