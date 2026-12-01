#!/bin/sh
set -eu
BASE=/mnt/us/extensions/kindle-market
APP=com.personal.kindlemarket
DB=/var/local/appreg.db
COMMAND="/usr/bin/mesquite -l $APP -c file://$BASE/waf/"
mkdir -p "$BASE/runtime"
[ -x /usr/bin/mesquite ] || { printf '未找到目标固件的应用运行组件。\n'; exit 1; }
command -v sqlite3 >/dev/null 2>&1 || { printf '缺少设备注册工具。\n'; exit 1; }
[ -f "$DB" ] || { printf '未找到设备应用注册表。\n'; exit 1; }
[ "$(sqlite3 "$DB" 'PRAGMA table_info(handlerIds);' | wc -l | tr -d '[:space:]')" = 1 ] || { printf '设备注册表结构不在已核对范围内。\n'; exit 1; }
sqlite3 "$DB" 'SELECT handlerId,name,value FROM properties LIMIT 0;' >/dev/null
EXISTING=$(sqlite3 "$DB" "SELECT value FROM properties WHERE handlerId='$APP' AND name='command';")
if [ -n "$EXISTING" ] && [ "$EXISTING" != "$COMMAND" ]; then
 printf '同名应用已存在且来源不同，已停止注册。\n'; exit 1
fi
CHROME=$(sqlite3 "$DB" "SELECT value FROM properties WHERE handlerId='$APP' AND name='default-chrome-style';")
SEARCH=$(sqlite3 "$DB" "SELECT value FROM properties WHERE handlerId='$APP' AND name='searchbar-mode';")
if [ "$EXISTING" = "$COMMAND" ] && [ "$CHROME" = NH ] && [ "$SEARCH" = transient ]; then exit 0; fi
BACKUP="$BASE/runtime/appreg-before-install.sqlite"
if [ ! -f "$BACKUP" ]; then sqlite3 "$DB" ".backup '$BACKUP'"; fi
sqlite3 -bail "$DB" > /dev/null <<SQL
PRAGMA busy_timeout=3000;
BEGIN IMMEDIATE;
INSERT INTO handlerIds SELECT '$APP' EXCEPT SELECT * FROM handlerIds;
DELETE FROM properties WHERE handlerId='$APP' AND name IN ('command','unloadPolicy','framework','lipcId','default-chrome-style','searchbar-mode');
INSERT INTO properties (handlerId,name,value) VALUES ('$APP','command','$COMMAND');
INSERT INTO properties (handlerId,name,value) VALUES ('$APP','unloadPolicy','unloadOnPause');
INSERT INTO properties (handlerId,name,value) VALUES ('$APP','framework','');
INSERT INTO properties (handlerId,name,value) VALUES ('$APP','lipcId','$APP');
INSERT INTO properties (handlerId,name,value) VALUES ('$APP','default-chrome-style','NH');
INSERT INTO properties (handlerId,name,value) VALUES ('$APP','searchbar-mode','transient');
COMMIT;
SQL
printf '自选行情入口已注册。\n'
