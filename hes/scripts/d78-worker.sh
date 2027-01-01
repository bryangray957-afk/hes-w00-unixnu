umask 077
set -C
cd /private/tmp || exit 1
[[ -s reply2 ]] && exit 0
[[ -s request ]] || exit 0
read -r client a b < request || exit 2
[[ $a == 19 && $b == 23 ]] || exit 3
slot=1
[[ -s reply1 ]] && slot=2
printf '%s %s %s %s\n' "$$" "$PPID" "$client" "$((a+b))" > "reply$slot"
