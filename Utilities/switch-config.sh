#!/bin/bash
# Switch which config OpenCore uses on an EFI partition (OpenCore only reads EFI/OC/config.plist).
#   sudo bash switch-config.sh irisxe   after installing the IrisXe driver (graphics acceleration)
#   sudo bash switch-config.sh base     back to the base config (no acceleration; use if graphics break)
# Optional 2nd argument: the EFI volume, e.g. /Volumes/EFI or /Volumes/OPENCORE. Default: the
# internal EFI partition of the boot disk, mounted for you.
set -euo pipefail
[ "$(id -u)" = 0 ] || { echo "Run with sudo."; exit 1; }
case "${1:-}" in
  base)   SRC=config-base.plist ;;
  irisxe) SRC=config-irisxe.plist ;;
  *) echo "Usage: sudo bash $0 base|irisxe [/Volumes/EFI-volume]"; exit 1 ;;
esac
HERE=0
if [ -n "${2:-}" ]; then MNT="$2"; else
  ESP=$(diskutil list "$(diskutil info / | awk -F': *' '/Part of Whole/{print $2}')" 2>/dev/null | awk '/EFI/{print $NF; exit}')
  [ -n "$ESP" ] || ESP=disk0s1
  MNT=$(diskutil info "$ESP" | awk -F': *' '/Mount Point/{print $2}')
  if [ -z "$MNT" ]; then diskutil mount "$ESP" >/dev/null; MNT=$(diskutil info "$ESP" | awk -F': *' '/Mount Point/{print $2}'); HERE=1; fi
  trap '[ $HERE = 1 ] && diskutil unmount "$ESP" >/dev/null || true' EXIT
fi
OC="$MNT/EFI/OC"
[ -f "$OC/OpenCore.efi" ] || { echo "No OpenCore in $OC"; exit 1; }
# Keep a copy of the base config the first time, so it can always be restored.
[ -f "$OC/config-base.plist" ] || cp "$OC/config.plist" "$OC/config-base.plist"
[ -f "$OC/$SRC" ] || { echo "Missing $OC/$SRC"; exit 1; }
cp "$OC/config.plist" "$OC/config-previous.plist"
cp "$OC/$SRC" "$OC/config.plist"
echo "OpenCore in $OC now uses $SRC (previous config saved as config-previous.plist). Restart to apply."
