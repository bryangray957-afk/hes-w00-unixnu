#!/bin/sh
# Resolve Automation permission before the short kernel request window.
set -eu
[ "$HOME" = /Users/hes ] && [ "$(/usr/bin/id -u)" = 501 ] || exit 1
helper=/private/var/ngpu/bin/hes-fbmenu
/usr/bin/osascript -e 'tell application "System Events" to get its name' >/dev/null || exit 1
"$helper" || { rc=$?; [ "$rc" = 2 ] && exit 0; exit 1; }
if ! /usr/bin/osascript -e 'tell application "System Events" to restart'; then
    "$helper" --cancel || :
    exit 1
fi
