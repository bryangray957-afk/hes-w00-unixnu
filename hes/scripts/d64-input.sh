export IGNOREEOF=3 BASH_SILENCE_DEPRECATION_WARNING=1 TERM=dumb PS1='' PS2='' HISTFILE=/dev/null
printf 'D64 START PID %s\n' "$$"
output=$(/usr/bin/script -q /dev/null /bin/bash --noprofile --norc --noediting -i -s 2>&1 <<'COMMANDS'
[[ $- == *i* && -t 0 && -t 1 && -t 2 ]] || exit 41
printf "ROW SHELL %s PID %s\n" "$BASH_VERSION" "$$"
cd /bin || exit 42
printf "ROW PWD %s\n" "$PWD"
set -- /bin/*
printf "ROW BIN %s FILES\n" "$#"
v=$(/bin/echo 21) || exit 43
printf "ROW ECHO %s DOUBLE %s\n" "$v" "$((v*2))"
exit 0
COMMANDS
)
rc=$?
count=0
while IFS= read -r line; do
    line=${line%$'\r'}
    case "$line" in
        'ROW SHELL '*|'ROW PWD /bin'|'ROW BIN '*|'ROW ECHO 21 DOUBLE 42')
            printf 'D64 %s\n' "${line#ROW }"
            count=$((count+1));;
    esac
done <<< "$output"
printf 'D64 END ROWS %s RC %s\n' "$count" "$rc"
[[ $count == 4 && $rc == 0 && $output == *'ROW ECHO 21 DOUBLE 42'* ]]
