#!/usr/bin/env bash
# The X server owns an isolated virtual screen only.
set -euo pipefail
bin="${1:-out/linux/nettracer}"
QT_QUICK_BACKEND=software LIBGL_ALWAYS_SOFTWARE=1 \
xvfb-run -a -s '-screen 0 1920x1080x24 -nolisten tcp' \
   sh -eu -c 'NETTRACER_XVFB="$DISPLAY" "$1" --virtual-display --size 1500 870 --test-ui' _ "$bin"
