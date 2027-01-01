printf 'D63 START PID %s\n' "$$"
export TERM=dumb PS1='' PS2='' HISTFILE=/dev/null
output=$(printf '19 23\n' | /usr/bin/script -q /dev/null /bin/bash --noprofile --norc --noediting -i -c '
    [[ $- == *i* && -t 0 && -t 1 && -t 2 ]] || exit 41
    for attempt in 1 2 3; do read -r -t 2 a b && break; done
    [[ $a == 19 && $b == 23 ]] || exit 42
    printf "PTYOK %s\n" "$((a+b))"
' 2>&1)
rc=$?
if [[ $rc == 0 && "$output" == *"PTYOK 42"* ]]; then
    printf 'D63 PID %s TTY 012 INTERACTIVE RX 42 RC 0\n' "$$"
else
    printf 'D63 FAIL RC %s %.40s\n' "$rc" "$output"
    exit 1
fi
