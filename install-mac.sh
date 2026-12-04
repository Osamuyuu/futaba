#!/bin/bash
# Futaba for macOS: download the latest release and install it for the current user (no admin password).
#   curl -fsSL https://raw.githubusercontent.com/Osamuyuu/futaba/main/install-mac.sh | bash
# Files downloaded with curl are not quarantined by macOS, so Gatekeeper does not block the plug-ins.
set -e
URL="https://github.com/Osamuyuu/futaba/releases/latest/download/Futaba-mac.zip"
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "Downloading Futaba..."
curl -fsSL "$URL" -o "$TMP/Futaba-mac.zip"
ditto -x -k "$TMP/Futaba-mac.zip" "$TMP"

mkdir -p "$VST3_DIR" "$AU_DIR"
rm -rf "$VST3_DIR/Futaba.vst3" "$AU_DIR/Futaba.component"
cp -R "$TMP/Futaba-mac/Futaba.vst3" "$VST3_DIR/"
cp -R "$TMP/Futaba-mac/Futaba.component" "$AU_DIR/"
xattr -dr com.apple.quarantine "$VST3_DIR/Futaba.vst3" "$AU_DIR/Futaba.component" 2>/dev/null || true
killall -9 AudioComponentRegistrar 2>/dev/null || true

echo "[OK] Futaba installed:"
echo "  $VST3_DIR/Futaba.vst3"
echo "  $AU_DIR/Futaba.component"
for f in /Library/Audio/Plug-Ins/VST3/Futaba.vst3 /Library/Audio/Plug-Ins/Components/Futaba.component; do
    if [ -e "$f" ]; then
        echo "Note: an older copy is also in $f - remove it with:  sudo rm -rf \"$f\""
    fi
done
echo "Restart Studio One / Logic."
