#!/bin/bash
# Futaba installer for macOS: copies the plug-ins into your user plug-in folders (no admin password needed).
cd "$(dirname "$0")" || exit 1
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"

if [ ! -d "Futaba.vst3" ] || [ ! -d "Futaba.component" ]; then
    echo "[FAIL] Futaba.vst3 / Futaba.component not found next to this script."
    read -n 1 -s -r -p "Press any key to close"; echo
    exit 1
fi

mkdir -p "$VST3_DIR" "$AU_DIR"
rm -rf "$VST3_DIR/Futaba.vst3" "$AU_DIR/Futaba.component"
cp -R "Futaba.vst3" "$VST3_DIR/" && cp -R "Futaba.component" "$AU_DIR/"

# Files downloaded from the internet are quarantined by macOS (the plug-ins are not notarized).
xattr -dr com.apple.quarantine "$VST3_DIR/Futaba.vst3" "$AU_DIR/Futaba.component" 2>/dev/null
# Let macOS re-read the list of Audio Units.
killall -9 AudioComponentRegistrar 2>/dev/null

if [ -d "$VST3_DIR/Futaba.vst3" ] && [ -d "$AU_DIR/Futaba.component" ]; then
    echo "[OK] Installed:"
    echo "  $VST3_DIR/Futaba.vst3"
    echo "  $AU_DIR/Futaba.component"
    echo "Restart Studio One / Logic. Look for Futaba (vendor: Osamuyuu)."
else
    echo "[FAIL] Copy failed."
fi
read -n 1 -s -r -p "Press any key to close"; echo
