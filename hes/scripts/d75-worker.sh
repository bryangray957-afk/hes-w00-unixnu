umask 077
printf 'D64 D75 WORKER ENTER PID %s\n' "$$"
stage=EARLY
for attempt in {1..12}; do
    if [[ -e /private/tmp/request ]]; then
        stage=READ
        if read -r client a b < /private/tmp/request; then
            [[ $a == 19 && $b == 23 ]] || stage=INVALID
            if [[ $stage == READ ]]; then
                stage=WRITE
                printf '%s %s %s %s\n' "$$" "$PPID" "$client" "$((a+b))" > /private/tmp/reply && exit 0
            fi
        fi
    fi
    printf '%s\n' "$stage" > /private/tmp/status
    /bin/sleep 1 || exit 3
done
exit 4
