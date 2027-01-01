export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D79 TMPFS 8M UID %s\n' "$EUID"
msg=$(/sbin/mount_tmpfs -o nosuid,nodev,noexec -s 8388608 "$TMPDIR" 2>&1)
rc=$?
printf 'D64 MOUNT RC %s %.40s\n' "$rc" "${msg: -40}"
if ((rc)); then
    printf 'D64 ERR %.48s\n' "$msg"
    exit 1
fi
umask 077
set -C
printf 'D64 CLIENT PID %s PPID %s\n' "$$" "$PPID"
exec 8</dev/console || exit 2
[[ -t 8 ]] || exit 2
printf '%s 19 23\n' "$$" > "$TMPDIR/request" || exit 4
printf 'D64 D79 REQUEST SENT\n'
control=NONE
count=0
start=$SECONDS
seen=" "
while :; do
    if [[ -s $TMPDIR/control ]] && read -r worker parent client < "$TMPDIR/control"; then
        control=INVALID
        [[ $parent == 1 && $client == $$ ]] && control=OK
    fi
    reply=$TMPDIR/reply$((count+1))
    if ((count < 6)) && [[ -s $reply ]] && read -r pid parent client sum < "$reply"; then
        printf 'D64 TIMER PID %s PPID %s SEC %s\n' "$pid" "$parent" "$((SECONDS-start))"
        if [[ $parent != 1 || $PPID != 1 || $pid == $$ || $seen == *" $pid "* || -z $pid || $client != $$ || $sum != 42 ]]; then
            printf 'D64 D79 INVALID REPLY\n'
            exit 5
        fi
        seen="$seen$pid "
        ((count+=1))

    fi
    elapsed=$((SECONDS-start))
    if ((elapsed >= next_report)); then
        next_report=$((elapsed+5))
        printf 'D64 D79 SEC %s CONTROL %s TIMER %s\n' "$elapsed" "$control" "$count"
    fi
    ((elapsed >= 70)) && break
    IFS= read -r -n 1 -t 1 -u 8 ignored || :

done
exec 8<&-
printf 'D64 D79 CONTROL %s TIMER %s OF 6 SEC %s\n' "$control" "$count" "$elapsed"
[[ $control == OK && $count == 6 ]]
