#!/system/bin/sh
MODDIR="${0%/*}"

# 等待 /data 解密挂载完毕
until [ -d "/data/user/0" ]; do
  sleep 2
done

# 若配置中显式禁用了模块，则跳过开机缓存巡检
if [ -f "$MODDIR/config.prop" ] && grep -Eq '^[[:space:]]*enabled[[:space:]]*=[[:space:]]*(0|false)' "$MODDIR/config.prop" 2>/dev/null; then
  exit 0
fi

MODEL_UUID="7a03bac2-692f-3d17-a2cd-a1b0721ffd0e"
HW_UUID="8fa14cdd-754f-31cc-a554-c9e71929cce7"

# 解析 users 配置
USERS_CFG="all"
if [ -f "$MODDIR/config.prop" ]; then
  PARSED=$( sed -n 's/^[[:space:]]*users[[:space:]]*=[[:space:]]*\([^#[:space:]]*\).*/\1/p' "$MODDIR/config.prop" | tail -n 1 )
  [ -n "$PARSED" ] && USERS_CFG="$PARSED"
fi

user_allowed() {
  _u="$1"
  if [ "$USERS_CFG" = "all" ] || [ "$USERS_CFG" = "*" ]; then
    return 0
  fi
  case ",$USERS_CFG," in
    *,"$_u",*) return 0 ;;
  esac
  return 1
}

for USER_DIR in /data/user/*; do
  [ -d "$USER_DIR/com.tencent.mm/.auth_cache" ] || continue
  UID_NUM="${USER_DIR##*/}"
  user_allowed "$UID_NUM" || continue

  AC_DIR="$USER_DIR/com.tencent.mm/.auth_cache"
  NEED_CLEAN=0

  if [ -d "$AC_DIR/$MODEL_UUID" ]; then
    SLOT0="$AC_DIR/$MODEL_UUID/0"
    if [ ! -f "$SLOT0" ] || ! grep -q "^SM-F9560," "$SLOT0" 2>/dev/null; then
      NEED_CLEAN=1
    fi
  fi
  if [ -d "$AC_DIR/$HW_UUID" ]; then
    HWSLOT0="$AC_DIR/$HW_UUID/0"
    if [ ! -f "$HWSLOT0" ] || ! grep -q "^samsungSM-F9560" "$HWSLOT0" 2>/dev/null; then
      NEED_CLEAN=1
    fi
  fi

  if [ "$NEED_CLEAN" -eq 1 ]; then
    rm -rf "$AC_DIR/$MODEL_UUID" "$AC_DIR/$HW_UUID"
  fi
done
