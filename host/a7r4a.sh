#!/bin/bash
# A7R4A 终端注入脚本（R4A 1.11 移植，离线适配）（Mac，无需 App）
# 用法：./a7r4a.sh push   （默认，注入最新 addon 并打印日志）
#       ./a7r4a.sh crash  （注入并录制终端原始输出到 crash_capture.txt，抓崩溃现场）
#       ./a7r4a.sh log    （只看相机里的 addon 日志）
#       ./a7r4a.sh probe  （探测相机）
DIR="$(cd "$(dirname "$0")" && pwd)"
cmd="${1:-push}"; [ $# -gt 0 ] && shift

if [ "$(id -u)" -ne 0 ] && [ -z "$A7R4_ELEV" ]; then
  export A7R4_ELEV=1
  exec osascript \
    -e 'with timeout of 900 seconds' \
    -e "do shell script \"/bin/bash '$DIR/a7r4a.sh' $cmd $*\" with administrator privileges" \
    -e 'end timeout'
fi

PY="$DIR/python/bin/python3"
# 便携 python 未入库时回退系统 python3（需 pip3 install pyusb pycryptodome + libusb）
if [ ! -x "$PY" ]; then PY="$(command -v python3 || true)"; fi
if [ -z "$PY" ]; then echo "需要 python3（或把便携 python 放到 $DIR/python）"; exit 1; fi
TK="$DIR/toolkit"
export PYTHONDONTWRITEBYTECODE=1 PYTHONNOUSERSITE=1
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
cd "$TK" || exit 1
case "$cmd" in
  push)  exec "$PY" tools/quick_push.py "$@" ;;
  crash) exec "$PY" tools/quick_push.py --capture "$@" ;;
  log)   exec "$PY" tools/show_addon_log.py "$@" ;;
  probe) exec "$PY" tools/probe_camera.py "$@" ;;
  remote) exec "$PY" tools/remote_key_probe.py "$@" ;;
  *) echo "用法: $0 push|crash|log|probe|remote"; exit 1 ;;
esac
