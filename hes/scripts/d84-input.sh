export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D84 TMPFS 8M UID %s\n' "$EUID"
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
printf '%s 19 23\n' "$$" > "$TMPDIR/request" || exit 4
printf 'D64 D84 REQUEST SENT\n'
control=NONE
start=$SECONDS
worker=NONE
for round in {0..14}; do
    if [[ $control == NONE && -s $TMPDIR/control ]] && read -r worker parent client < "$TMPDIR/control"; then
        control=INVALID
        [[ $parent == 1 && $client == $$ ]] && control=OK
    fi
    elapsed=$((SECONDS-start))
    printf 'D64 D84 SEC %s N %s\n' "$elapsed" "$round"
    ((round == 14)) && break
    /bin/sleep 5 || {
        printf 'D64 D84 SLEEP ERROR %s ROUND %s\n' "$?" "$round"
        exit 6
    }
done
printf 'D64 D84 DONE PID %s SEC %s CONTROL %s\n' "$$" "$elapsed" "$control"
[[ $control == OK ]]
