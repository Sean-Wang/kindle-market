#!/bin/sh
set -eu
BASE=/mnt/us/extensions/kindle-market
RUNTIME="$BASE/runtime"
if [ -f "$RUNTIME/agent.pid" ]; then
 AGENT_PID=$(cat "$RUNTIME/agent.pid")
 case "$AGENT_PID" in ''|*[!0-9]*) AGENT_PID=0;; esac
 if [ "$AGENT_PID" -gt 0 ] && [ "$(readlink "/proc/$AGENT_PID/exe" 2>/dev/null || true)" = "$BASE/bin/market-agent" ]; then kill "$AGENT_PID" 2>/dev/null || true; fi
fi
if [ -f "$RUNTIME/original-sleep" ]; then
 ORIGINAL=$(cat "$RUNTIME/original-sleep")
 case "$ORIGINAL" in ''|*[!0-9]*) printf '原休眠状态无效，未修改系统设置。\n'; exit 1;; esac
 lipc-set-prop com.lab126.powerd preventScreenSaver "$ORIGINAL"
 rm -f "$RUNTIME/original-sleep"
fi
printf '已结束自选行情的保活，恢复本应用进入前的休眠状态。\n'
