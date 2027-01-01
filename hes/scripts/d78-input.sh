export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D78 TMPFS 8M UID %s\n' "$EUID"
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
printf 'D64 D78 REQUEST SENT\n'
control=NONE
count=0
start=$SECONDS
for attempt in {1..26}; do
    if [[ -s $TMPDIR/control ]] && read -r worker parent client < "$TMPDIR/control"; then
        control=INVALID
        [[ $parent == 1 && $client == $$ ]] && control=OK
    fi
    reply=$TMPDIR/reply$((count+1))
    if [[ -s $reply ]] && read -r pid parent client sum < "$reply"; then
        printf 'D64 TIMER PID %s PPID %s SEC %s\n' "$pid" "$parent" "$((SECONDS-start))"
        if [[ $parent != 1 || $PPID != 1 || $pid == $$ || $pid == "$previous" || $client != $$ || $sum != 42 ]]; then
            printf 'D64 D78 INVALID REPLY\n'
            exit 5
        fi
        previous=$pid
        ((count+=1))
        [[ $count == 2 ]] && break
    fi
    elapsed=$((SECONDS-start))
    if ((attempt % 3 == 1)); then
        printf 'D64 D78 SEC %s CONTROL %s TIMER %s\n' "$elapsed" "$control" "$count"
    fi
    ((elapsed >= 25)) && break
    IFS= read -r -n 1 -t 1 -u 8 ignored || :

done
exec 8<&-
printf 'D64 D78 CONTROL %s TIMER %s OF 2\n' "$control" "$count"
[[ $control == OK && $count == 2 ]]
