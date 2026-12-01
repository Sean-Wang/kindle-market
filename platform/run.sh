#!/bin/sh
set -eu
BASE=/mnt/us/extensions/kindle-market
APP=com.personal.kindlemarket
RUNTIME="$BASE/runtime"
LOCK="$RUNTIME/launch.lock"
mkdir -p "$RUNTIME"
if [ "$(uname -m)" != armv7l ] || ! grep -q '5.16.2.1.1' /etc/prettyversion.txt; then
 printf '本包仅针对第七代 Paperwhite、固件五点十六点二点一点一核对，请先运行自检。\n'; exit 1
fi
if [ "$(id -u)" != 0 ]; then printf '请先完成越狱，并从书库中的自选行情入口启动。\n'; exit 1; fi
if ! mkdir "$LOCK" 2>/dev/null; then
 OWNER=$(cat "$LOCK/owner" 2>/dev/null || true)
 case "$OWNER" in ''|*[!0-9]*) OWNER=0;; esac
 if [ "$OWNER" -gt 0 ] && [ -r "/proc/$OWNER/cmdline" ] && tr '\000' ' ' < "/proc/$OWNER/cmdline" | grep -F "$BASE/run.sh" >/dev/null; then
  printf '自选行情已在运行。\n'; exit 0
 fi
 rm -f "$LOCK/owner"
 rmdir "$LOCK" || { printf '旧运行锁无法清理，请运行恢复休眠。\n'; exit 1; }
 mkdir "$LOCK"
fi
printf '%s\n' "$$" > "$LOCK/owner"
AGENT_PID=0
SLEEP_HELD=0
ORIGINAL_SLEEP=
cleanup() {
 trap - EXIT INT TERM HUP
 if [ "$AGENT_PID" -gt 0 ] && [ "$(readlink "/proc/$AGENT_PID/exe" 2>/dev/null || true)" = "$BASE/bin/market-agent" ]; then kill "$AGENT_PID" 2>/dev/null || true; fi
 if [ "$SLEEP_HELD" = 1 ]; then
  if lipc-set-prop com.lab126.powerd preventScreenSaver "$ORIGINAL_SLEEP"; then rm -f "$RUNTIME/original-sleep"; fi
 fi
 ACTIVE=$(lipc-get-prop com.lab126.appmgrd activeApp 2>/dev/null || true)
 if [ "$ACTIVE" = "$APP" ]; then lipc-set-prop com.lab126.appmgrd backward 1 || true; fi
 if [ "$AGENT_PID" -gt 0 ]; then wait "$AGENT_PID" 2>/dev/null || true; fi
 rm -f "$RUNTIME/agent.pid" "$LOCK/owner"
 rmdir "$LOCK" 2>/dev/null || true
}
trap cleanup EXIT
trap 'exit 0' INT TERM HUP
if [ -f "$RUNTIME/original-sleep" ]; then
 SAVED=$(cat "$RUNTIME/original-sleep")
 case "$SAVED" in ''|*[!0-9]*) printf '原休眠记录无效，请先运行自检。\n'; exit 1;; esac
 lipc-set-prop com.lab126.powerd preventScreenSaver "$SAVED"
 rm -f "$RUNTIME/original-sleep"
fi
"$BASE/bin/market-agent" --root "$BASE" --check-config
sh "$BASE/register-waf.sh"
ORIGINAL_SLEEP=$(lipc-get-prop com.lab126.powerd preventScreenSaver)
case "$ORIGINAL_SLEEP" in ''|*[!0-9]*) printf '无法读取原休眠状态，已停止启动。\n'; exit 1;; esac
printf '%s\n' "$ORIGINAL_SLEEP" > "$RUNTIME/original-sleep"
SLEEP_HELD=1
lipc-set-prop com.lab126.powerd preventScreenSaver 1
"$BASE/bin/market-agent" --root "$BASE" > "$RUNTIME/service.log" 2>&1 &
AGENT_PID=$!
printf '%s\n' "$AGENT_PID" > "$RUNTIME/agent.pid"
READY=0
for INDEX in 1 2 3 4 5 6 7 8 9 10; do
 if ! kill -0 "$AGENT_PID" 2>/dev/null; then printf '行情程序未启动，请打开自检结果。\n'; exit 1; fi
 if wget -q -O /dev/null http://127.0.0.1:8641/api/state; then READY=1; break; fi
 sleep 1
done
[ "$READY" = 1 ] || { printf '本机行情端口未就绪。\n'; exit 1; }
lipc-set-prop com.lab126.appmgrd start "app://$APP"
SEEN=0
for INDEX in 1 2 3 4 5 6 7 8 9 10; do
 ACTIVE=$(lipc-get-prop com.lab126.appmgrd activeApp)
 if [ "$ACTIVE" = "$APP" ]; then SEEN=1; break; fi
 sleep 1
done
[ "$SEEN" = 1 ] || { printf '全屏界面未进入前台，请保存自检结果。\n'; exit 1; }
while kill -0 "$AGENT_PID" 2>/dev/null; do
 ACTIVE=$(lipc-get-prop com.lab126.appmgrd activeApp 2>/dev/null || true)
 POWER=$(lipc-get-prop com.lab126.powerd state 2>/dev/null || true)
 if [ "$ACTIVE" != "$APP" ] || [ "$POWER" != active ]; then break; fi
 sleep 2
done
