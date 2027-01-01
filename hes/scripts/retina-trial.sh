# Guest LaunchAgent. Never change modes before a separate restore process is ready.
set -eu
umask 077
[ "$HOME" = /Users/hes ] || exit 1
sleep 25
d=$(mktemp -d "$HOME/.hes-display.XXXXXX")
exec > "$d/log" 2>&1
script=$1
run_probe() { /usr/bin/osascript -l JavaScript -e "$script" "$@"; }
[ "$(run_probe ask)" = yes ] || exit 0
run_probe guard "$d" > "$d/ready" &
guard=$!
for i in 1 2 3 4 5 6 7 8; do
    if [ -s "$d/ready" ]; then break; fi
    sleep 1
done
if read -r expiry < "$d/ready" && kill -0 "$guard" 2>/dev/null; then
    if [ "$(run_probe try "$d" "$expiry")" = keep ]; then : > "$d/keep"; fi
fi
: > "$d/done"
wait "$guard"
