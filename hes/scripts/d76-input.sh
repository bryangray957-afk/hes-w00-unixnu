export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D76 TMPFS 8M UID %s\n' "$EUID"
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
/bin/sleep 3 || exit 2
printf '%s 19 23\n' "$$" > "$TMPDIR/request" || exit 4
printf 'D64 D76 REQUEST SENT\n'
stage=UNSEEN
control=NONE
for attempt in {1..20}; do
    if [[ -s $TMPDIR/control ]] && read -r worker parent client < "$TMPDIR/control"; then
        control=INVALID
        [[ $parent == 1 && $client == $$ ]] && control=OK
    fi
    if [[ -s $TMPDIR/reply ]] && read -r pid parent client sum timing < "$TMPDIR/reply"; then
        stage=INVALID
        if [[ $parent == 1 && $PPID == 1 && $pid != $$ && $client == $$ && $sum == 42 ]]; then
            stage=$timing
        fi
        [[ $control == OK ]] && break
    elif [[ -s $TMPDIR/status ]]; then
        read -r stage < "$TMPDIR/status"
    fi
    /bin/sleep 1 || exit 6
done
printf 'D64 D76 CONTROL %s DIR %s\n' "$control" "$stage"
[[ $control == OK && $stage == AFTER ]]
