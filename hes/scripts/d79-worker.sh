umask 077
set -C
cd /private/tmp || exit 1
[[ -s reply6 ]] && exit 0
[[ -s request ]] || exit 0
read -r client a b < request || exit 2
[[ $a == 19 && $b == 23 ]] || exit 3
for slot in {1..6}; do
    [[ -s reply$slot ]] || break
done
printf '%s %s %s %s\n' "$$" "$PPID" "$client" "$((a+b))" > "reply$slot"
