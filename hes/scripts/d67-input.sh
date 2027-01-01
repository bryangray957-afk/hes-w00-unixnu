export LC_ALL=C
shopt -s nullglob
nodes=(/dev/*)
disks=(/dev/md[0-9]*)
printf 'D64 D67 DEV %s MD %s UID %s\n' "${#nodes[@]}" "${disks[*]:-NONE}" "$EUID"
printf 'D64 OPENING CONSOLE\n'
if { exec 8</dev/console; } 2>/dev/null; then
    if [[ -t 8 ]]; then
        printf 'D64 CONSOLE OPEN TTY YES READ 3S\n'
        start=$SECONDS
        IFS= read -r -n 1 -t 3 -u 8 key
        result=$?
        printf 'D64 READ RC %s SEC %s LEN %s\n' "$result" "$((SECONDS-start))" "${#key}"
    else
        printf 'D64 CONSOLE OPEN TTY NO\n'
    fi
    exec 8<&-
else
    printf 'D64 CONSOLE OPEN FAILED\n'
fi
output=$(printf '19 23\n' | /usr/bin/script -q /dev/null /bin/bash --noprofile --norc --noediting -i -c '
    [[ -t 0 && -t 1 && -t 2 ]] || exit 41
    for attempt in 1 2 3; do read -r -t 2 a b && break; done
    [[ $a == 19 && $b == 23 ]] || exit 42
    printf "PTYOK %s\n" "$((a+b))"
' 2>&1)
rc=$?
if [[ $rc == 0 && $output == *"PTYOK 42"* ]]; then
    printf 'D64 D67 PTY RX 42 RC 0\n'
else
    printf 'D64 D67 PTY FAIL RC %s\n' "$rc"
    exit 1
fi
