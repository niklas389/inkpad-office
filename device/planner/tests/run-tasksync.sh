#!/bin/sh
# Starts a throw-away Radicale with the repository's config, seeds it, runs tasksynctest.
# Needs: python3 with radicale + bcrypt (pip install radicale bcrypt), curl.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
W=$(mktemp -d)
PORT=5239
RADICALE=${RADICALE:-radicale}
sed -e "s#/etc/radicale/users#$W/users#" -e "s#/var/lib/radicale#$W/data#" \
    -e "s#0.0.0.0:5232#127.0.0.1:$PORT#" -e "s#^delay = 2#delay = 0#" \
    "$HERE/../../server/caldav/config/config" > "$W/config"
python3 -c "import bcrypt;print('niklas:'+bcrypt.hashpw(b'test',bcrypt.gensalt()).decode())" > "$W/users"
$RADICALE --config "$W/config" > "$W/radicale.log" 2>&1 &
PID=$!
trap 'kill $PID; rm -rf "$W"' EXIT
sleep 2
B="http://niklas:test@127.0.0.1:$PORT/niklas"
mk() { curl -sf -X MKCOL -H 'Content-Type: application/xml' --data "<?xml version=\"1.0\"?><mkcol xmlns=\"DAV:\" xmlns:C=\"urn:ietf:params:xml:ns:caldav\"><set><prop><resourcetype><collection/><C:calendar/></resourcetype><C:supported-calendar-component-set><C:comp name=\"$2\"/></C:supported-calendar-component-set><displayname>$3</displayname></prop></set></mkcol>" "$B/$1/" >/dev/null; }
mk tasks VTODO Tasks
mk shopping VTODO Shopping
mk inkpad VEVENT InkPad
printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\nBEGIN:VTODO\r\nUID:seeded\r\nDTSTAMP:20261201T000000Z\r\nSUMMARY:Seeded task\r\nDUE;VALUE=DATE:20261210\r\nX-APPLE-SORT-ORDER:42\r\nEND:VTODO\r\nEND:VCALENDAR\r\n' \
  | curl -sf -X PUT -H 'Content-Type: text/calendar' --data-binary @- "$B/tasks/seeded.ics"
printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//phone//EN\r\nBEGIN:VTODO\r\nUID:seeded\r\nDTSTAMP:20261205T000000Z\r\nSUMMARY:Changed on phone\r\nEND:VTODO\r\nEND:VCALENDAR\r\n' > "$W/seeded-server-edit.ics"
mkdir -p "$W/store" "$W/offline"
printf '[caldav]\nurl=http://127.0.0.1:%s/niklas/\nusername=niklas\npassword=test\n' $PORT > "$W/store/config.ini"
printf '[caldav]\nurl=http://127.0.0.1:1/niklas/\nusername=niklas\npassword=test\n' > "$W/offline/config.ini"
DAV_BASE="$B/" "$HERE/build/host/tasksynctest" "$W/store"
