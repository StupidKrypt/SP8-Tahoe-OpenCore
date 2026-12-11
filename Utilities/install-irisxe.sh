#!/bin/bash
# Installs the IrisXe driver v1.3.0 (zep245/IrisXe-macos-driver) the way it was installed on the tested Surface Pro 8.
# Download these three files from the driver's v1.3.0 release into one folder first:
#   nmxgpu-macos-15.zip   nmx-vulkan-macos-15-intel.zip   IrisXe.Manager.app.zip
# Then, booted with config-base.plist:
#   sudo bash install-irisxe.sh ~/Downloads/irisxe
# It runs the driver's own installer (irisxe-manager.sh), which backs up any file it replaces.
set -u
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
[ "$(id -u)" = 0 ] || { echo "Run with: sudo bash $0 <folder with the three zips>"; exit 1; }
SRC="${1:-}"
[ -d "$SRC" ] || { echo "Usage: sudo bash $0 <folder with the three zips>"; exit 1; }
W="/Library/Application Support/IrisXe/install-1.3.0"
if [ "$(sysctl -n kern.safeboot 2>/dev/null)" = 1 ]; then echo "STOP: Safe Mode. Boot normally with config-base.plist."; exit 1; fi
if [ -d /Library/Extensions/AppleIntelTGLCompat.kext ] || [ -d /Library/Extensions/AppleIntelTGLGraphicsFramebuffer.kext ]; then
    echo "STOP: WhateverXe-Graphics is installed; remove it first (it conflicts with this driver)."; exit 1
fi
for z in nmxgpu-macos-15.zip nmx-vulkan-macos-15-intel.zip IrisXe.Manager.app.zip; do
    [ -f "$SRC/$z" ] || { echo "STOP: missing $SRC/$z"; exit 1; }
done
echo "== unpacking into $W"
rm -rf "$W"; mkdir -p "$W/nmxgpu" "$W/mesa" "$W/app"
ditto -x -k "$SRC/nmxgpu-macos-15.zip" "$W/nmxgpu" || exit 1
ditto -x -k "$SRC/nmx-vulkan-macos-15-intel.zip" "$W/mesa" || exit 1
ditto -x -k "$SRC/IrisXe.Manager.app.zip" "$W/app" || exit 1
rm -rf "$W/app/__MACOSX"
xattr -dr com.apple.quarantine "$W" 2>/dev/null
MGR="$W/app/IrisXe Manager.app/Contents/Resources/irisxe-manager.sh"
[ -f "$MGR" ] || { echo "STOP: installer script not found in the app"; exit 1; }
echo "== installing (driver's own installer; old files are backed up)"
bash "$MGR" install "$W/nmxgpu" gpu accel agdc "fullplugin@$W/mesa" plugin xlate autoarm
rc=$?
echo "== IrisXe Manager.app -> /Applications"
rm -rf "/Applications/IrisXe Manager.app"
ditto "$W/app/IrisXe Manager.app" "/Applications/IrisXe Manager.app" && xattr -dr com.apple.quarantine "/Applications/IrisXe Manager.app" 2>/dev/null
echo; bash "$MGR" status
echo
echo "Next: if macOS says a system extension was blocked, open System Settings > Privacy & Security, click Allow,"
echo "restart once, then: sudo bash switch-config.sh irisxe /Volumes/<EFI volume>   and restart."
exit $rc
