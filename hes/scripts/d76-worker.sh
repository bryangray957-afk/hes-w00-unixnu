umask 077
printf 'D64 D76 WORKER ENTER PID %s\n' "$$"
[[ -s /private/tmp/reply ]] && exit 0
timing=BEFORE
[[ -e /private/tmp/request ]] && timing=AFTER
stage=EARLY
for attempt in {1..12}; do
    if [[ -e /private/tmp/request ]]; then
        stage=READ
        if read -r client a b < /private/tmp/request; then
            [[ $a == 19 && $b == 23 ]] || stage=INVALID
            if [[ $stage == READ ]]; then
                stage=WRITE
                printf '%s %s %s %s %s\n' "$$" "$PPID" "$client" "$((a+b))" "$timing" > /private/tmp/reply && exit 0
            fi
        fi
    fi
    [[ -e /private/tmp/request ]] && printf '%s\n' "$stage" > /private/tmp/status
    /bin/sleep 1 || exit 3
done
exit 4
