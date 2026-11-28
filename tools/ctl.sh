#!/bin/sh
# Petite CLI pour piloter la webradio depuis un ordinateur.
#   ./tools/ctl.sh http://webradio.local list
#   ./tools/ctl.sh http://webradio.local play 2
#   ./tools/ctl.sh http://webradio.local add "Radio Nova" http://...
set -e
HOST="${1:-http://webradio.local}"
CMD="${2:-state}"
shift 2 2>/dev/null || true

post() { curl -s -X POST "$HOST$1" -H 'Content-Type: application/json' -d "$2"; echo; }

case "$CMD" in
  state)   curl -s "$HOST/api/state"; echo ;;
  list)    curl -s "$HOST/api/stations"; echo ;;
  play)    post /api/play "{\"id\":$1}" ;;
  stop)    post /api/stop '{}' ;;
  next)    post /api/next '{"delta":1}' ;;
  prev)    post /api/next '{"delta":-1}' ;;
  volume)  post /api/volume "{\"volume\":$1}" ;;
  add)     post /api/stations "{\"name\":\"$1\",\"url\":\"$2\"}" ;;
  del)     post /api/stations/delete "{\"id\":$1}" ;;
  wifi)    post /api/wifi "{\"ssid\":\"$1\",\"password\":\"$2\"}" ;;
  *)       echo "usage: $0 <host> state|list|play <id>|stop|next|prev|volume <0-100>|add <nom> <url>|del <id>|wifi <ssid> <pass>"; exit 1 ;;
esac
