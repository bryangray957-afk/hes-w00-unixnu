export IGNOREEOF=3 BASH_SILENCE_DEPRECATION_WARNING=1 TERM=dumb PS1='' PS2='' HISTFILE=/dev/null
printf 'D64 D65 START PID %s\n' "$$"
output=$(printf '%s\n' '[[ $- == *i* && -t 0 && -t 1 && -t 2 ]] || exit 41
printf "ROW SHELL %s PID %s\n" "$BASH_VERSION" "$$"
cd /bin || exit 42
printf "ROW PWD %s\n" "$PWD"
set -- /bin/*
printf "ROW BIN %s FILES\n" "$#"
v=$(/bin/echo 21) || exit 43
printf "ROW ECHO %s DOUBLE %s\n" "$v" "$((v*2))"
exit 0' | /usr/bin/script -q /dev/null /bin/bash --noprofile --norc --noediting -i -s 2>&1)
rc=$?
count=0
pending=$output$'\n'
while [[ -n $pending ]]; do
    line=${pending%%$'\n'*}
    pending=${pending#*$'\n'}
    line=${line%$'\r'}
    case "$line" in
        'ROW SHELL '*|'ROW PWD /bin'|'ROW BIN '*|'ROW ECHO 21 DOUBLE 42')
            printf 'D64 %s\n' "${line#ROW }"
            count=$((count+1));;
    esac
done
printf 'D64 END ROWS %s RC %s\n' "$count" "$rc"
[[ $count == 4 && $rc == 0 && $output == *'ROW ECHO 21 DOUBLE 42'* ]]
