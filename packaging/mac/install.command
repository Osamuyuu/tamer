#!/bin/bash
# Tamer installer for macOS: copies the plug-ins into your user plug-in folders (no admin password needed).
cd "$(dirname "$0")" || exit 1
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"

if [ ! -d "Tamer.vst3" ] || [ ! -d "Tamer.component" ]; then
    echo "[FAIL] Tamer.vst3 / Tamer.component not found next to this script."
    read -n 1 -s -r -p "Press any key to close"; echo
    exit 1
fi

mkdir -p "$VST3_DIR" "$AU_DIR"
rm -rf "$VST3_DIR/Tamer.vst3" "$AU_DIR/Tamer.component"
cp -R "Tamer.vst3" "$VST3_DIR/"
cp -R "Tamer.component" "$AU_DIR/"

# Files downloaded from the internet are quarantined by macOS (the plug-ins are not notarized).
xattr -dr com.apple.quarantine "$VST3_DIR/Tamer.vst3" "$AU_DIR/Tamer.component" 2>/dev/null
# Let macOS re-read the list of Audio Units.
killall -9 AudioComponentRegistrar 2>/dev/null

# "Installed" means: the plug-in binaries in place are the ones from this folder, byte for byte
# (an older copy that could not be replaced would otherwise still count as installed).
if cmp -s "Tamer.vst3/Contents/MacOS/Tamer" "$VST3_DIR/Tamer.vst3/Contents/MacOS/Tamer"    && cmp -s "Tamer.component/Contents/MacOS/Tamer" "$AU_DIR/Tamer.component/Contents/MacOS/Tamer"; then
    echo "[OK] Installed:"
    echo "  $VST3_DIR/Tamer.vst3"
    echo "  $AU_DIR/Tamer.component"
    for f in /Library/Audio/Plug-Ins/VST3/Tamer.vst3 /Library/Audio/Plug-Ins/Components/Tamer.component; do
        if [ -e "$f" ]; then
            echo "Note: an older copy is also in $f - remove it with:  sudo rm -rf \"$f\""
        fi
    done
    echo "Restart Studio One / Logic. Look for Tamer (vendor: Osamuyuu)."
else
    echo "[FAIL] The Tamer in your plug-in folders is not this version (see the messages above)."
    echo "  If an older copy there cannot be replaced, remove it and run this again:"
    echo "    sudo rm -rf \"$VST3_DIR/Tamer.vst3\" \"$AU_DIR/Tamer.component\""
fi
read -n 1 -s -r -p "Press any key to close"; echo
