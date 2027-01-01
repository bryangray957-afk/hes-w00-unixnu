umask 077
set -C
cd /private/tmp || exit 1
if [[ ! -e request ]]; then
    printf '%s\n' "$$" > early
    exit 2
fi
for attempt in 1 2 3; do
    if [[ -s request ]] && read -r client a b < request; then
        [[ $a == 19 && $b == 23 ]] || exit 3
        printf '%s %s %s %s\n' "$$" "$PPID" "$client" "$((a+b))" > reply
        exit $?
    fi
    /bin/sleep 1 || exit 4
done
exit 5
