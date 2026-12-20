# Installs the staged add-on once the game is closed. Never touches the running game.
G="/c/Program Files (x86)/Steam/steamapps/common/Automobilista 2"; NEW="$1"; VR="$2"; TAG="$3"   # VR: EasyPitVR.dll (optional); TAG: added to the backup folder name, e.g. -v0.47.0 (optional)
running(){ tasklist.exe | grep -qi ams2avx; }
for i in $(seq 1 4320); do
  if ! running; then
    sleep 3; running && continue
    B="${EASYPIT_BACKUP_DIR:-$HOME/.easypit-backups}/addon/$(date +%Y%m%d-%H%M%S)$TAG"; mkdir -p "$B"
    cp "$G/EasyPit.addon64" "$B/" && cmp "$G/EasyPit.addon64" "$B/EasyPit.addon64" && cp "$NEW" "$G/EasyPit.addon64" && cmp "$NEW" "$G/EasyPit.addon64" && { [ -z "$VR" ] || { [ -f "$G/EasyPitVR.dll" ] && cp "$G/EasyPitVR.dll" "$B/"; cp "$VR" "$G/EasyPitVR.dll" && cmp "$VR" "$G/EasyPitVR.dll"; }; } && { echo "INSTALLED $(date +%T), backup $B"; tasklist.exe | grep -i ams2avx; exit 0; }
    echo "copy failed, trying again"; rmdir "$B" 2>/dev/null
  fi
  sleep 5
done
echo "NOT INSTALLED: game stayed open"; exit 1
