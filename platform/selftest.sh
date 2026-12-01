#!/bin/sh
set -u
BASE=/mnt/us/extensions/kindle-market
mkdir -p "$BASE/runtime"
REPORT=/mnt/us/documents/行情自检结果.txt
{
 printf '自选行情设备自检\n\n'
 printf '设备架构：'; uname -m
 printf '内核版本：'; uname -r
 printf '设备固件：'; cat /etc/prettyversion.txt
 printf '\n'
 if [ "$(uname -m)" != armv7l ] || ! grep -q '5.16.2.1.1' /etc/prettyversion.txt; then printf '结果：当前设备不在本包核对范围内。\n'; exit 1; fi
 if [ "$(id -u)" != 0 ]; then printf '结果：当前入口没有越狱运行权限。\n'; exit 1; fi
 for TOOL in sqlite3 lipc-get-prop lipc-set-prop wget readlink; do
  if command -v "$TOOL" >/dev/null 2>&1; then printf '系统组件检查通过。\n'; else printf '结果：缺少必要系统组件。\n'; exit 1; fi
 done
 if [ ! -x /usr/bin/mesquite ]; then printf '结果：全屏应用引擎不存在。\n'; exit 1; fi
 printf '当前应用：'; lipc-get-prop com.lab126.appmgrd activeApp
 printf '休眠保活值：'; lipc-get-prop com.lab126.powerd preventScreenSaver
 "$BASE/bin/market-agent" --root "$BASE" --check-config || exit 1
 printf '\n配置与运行组件检查通过。\n'
 printf '请保持联网，再通过行情入口检查报价时间和断线恢复。\n'
 printf '此报告不包含行情密钥。\n'
} > "$REPORT" 2>&1
