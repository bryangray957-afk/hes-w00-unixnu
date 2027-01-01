umask 077
for attempt in {1..25}; do
    if [[ -s /private/tmp/request ]] && read -r client a b < /private/tmp/request; then
        [[ $a == 19 && $b == 23 ]] || exit 2
        printf '%s %s %s\n' "$$" "$PPID" "$client" > /private/tmp/control
        exit $?
    fi
    /bin/sleep 1 || exit 3
done
exit 4
