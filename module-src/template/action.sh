#!/system/bin/sh
MODDIR="${0%/*}"

echo "=== 微信平板协同模式 (wxpad_zygisk) 状态检查 ==="
if [ -f "$MODDIR/config.prop" ]; then
  grep -Ev '^[[:space:]]*(#|$)' "$MODDIR/config.prop" || true
fi

sh "$MODDIR/service.sh"
echo "- 已完成 .auth_cache 机型缓存巡检"

if command -v am >/dev/null 2>&1; then
  for USER_DIR in /data/user/*; do
    [ -d "$USER_DIR/com.tencent.mm" ] || continue
    UID_NUM="${USER_DIR##*/}"
    am force-stop --user "$UID_NUM" com.tencent.mm >/dev/null 2>&1 || am force-stop com.tencent.mm >/dev/null 2>&1 || true
    echo "- 已重启准备就绪: com.tencent.mm (User $UID_NUM)"
  done
fi
echo "=== 完成！现在打开微信即可生效 ==="
