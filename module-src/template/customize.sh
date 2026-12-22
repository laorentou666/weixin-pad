SKIPUNZIP=0

ui_print "=========================================="
ui_print "  微信平板协同模式 (Zero-Hook Zygisk) v1.0.0"
ui_print "  机型特征: Samsung SM-F9560 (零方法 Hook)"
ui_print "=========================================="

if [ "$ARCH" != "arm64" ] && [ "$ARCH" != "arm" ]; then
  abort "! 不支持的 CPU 架构: $ARCH (仅支持 arm64-v8a / armeabi-v7a)"
fi

ui_print "- 当前设备架构: $ARCH"

# 升级安装时保留用户已有的 config.prop
OLD_CFG="/data/adb/modules/wxpad_zygisk/config.prop"
if [ -f "$OLD_CFG" ]; then
  ui_print "- 检测到既有 config.prop，保留原配置"
  cp -af "$OLD_CFG" "$MODPATH/config.prop"
fi

# 检查 Magisk Zygisk / ZygiskNext / ReZygisk 状态并给出提示
ZYGISK_OK=0
if [ -d "/data/adb/modules/zygisksu" ] && [ ! -f "/data/adb/modules/zygisksu/disable" ]; then
  ZYGISK_OK=1
  ui_print "- 检测到 ZygiskNext / ReZygisk 已启用"
fi
if [ "$ZYGISK_OK" -eq 0 ] && command -v magisk >/dev/null 2>&1; then
  ZYGISK_SQL=$(magisk --sqlite "SELECT value FROM settings WHERE key='zygisk';" 2>/dev/null)
  case "$ZYGISK_SQL" in
    *value=1*)
      ZYGISK_OK=1
      ui_print "- 检测到 Magisk 内置 Zygisk 已启用"
      ;;
  esac
fi
if [ "$ZYGISK_OK" -eq 0 ]; then
  ui_print "! 提示: 未确认 Zygisk 开启状态，请确保已在 Magisk 设置中开启「Zygisk」(或安装 ZygiskNext/ReZygisk) 后重启生效"
fi

# 精准清理微信旧机型缓存 (.auth_cache 中的 MODEL 与 f 子目录，保留 DEVICE_ID/mmguid/autoauth.cfg)
MODEL_UUID="7a03bac2-692f-3d17-a2cd-a1b0721ffd0e"
HW_UUID="8fa14cdd-754f-31cc-a554-c9e71929cce7"
CLEANED_USERS=""

for USER_DIR in /data/user/*; do
  [ -d "$USER_DIR/com.tencent.mm/.auth_cache" ] || continue
  UID_NUM="${USER_DIR##*/}"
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
    CLEANED_USERS="$CLEANED_USERS $UID_NUM"
  fi
done

if [ -n "$CLEANED_USERS" ]; then
  ui_print "- 已精准清理微信旧机型缓存 (用户空间:$CLEANED_USERS)，保留登录态与聊天数据"
else
  ui_print "- 微信机型缓存检查完毕 (无旧机型残留)"
fi

# 确保模块目录上下文为 system_file，保证 zygote 在 preAppSpecialize 中可读取 config.prop
set_perm_recursive "$MODPATH" 0 0 0755 0644 u:object_r:system_file:s0
[ -f "$MODPATH/service.sh" ] && set_perm "$MODPATH/service.sh" 0 0 0755 u:object_r:system_file:s0
[ -f "$MODPATH/action.sh" ] && set_perm "$MODPATH/action.sh" 0 0 0755 u:object_r:system_file:s0

ui_print "- 安装完成，请重启手机以激活 Zygisk 模块！"
