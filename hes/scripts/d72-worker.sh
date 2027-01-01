umask 077
set -C
for attempt in {1..15}; do
    if [[ -s /private/tmp/request ]] && read -r client a b < /private/tmp/request; then
        [[ $a == 19 && $b == 23 ]] || exit 2
        printf '%s %s %s %s\n' "$$" "$PPID" "$client" "$((a+b))" > /private/tmp/reply
        exit $?
    fi
    /bin/sleep 1 || exit 4
done
exit 5
