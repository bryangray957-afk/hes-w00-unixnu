export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D71 TMPFS 8M UID %s\n' "$EUID"
msg=$(/sbin/mount_tmpfs -o nosuid,nodev,noexec -s 8388608 "$TMPDIR" 2>&1)
rc=$?
printf 'D64 MOUNT RC %s %.40s\n' "$rc" "${msg: -40}"
if ((rc)); then
    printf 'D64 ERR %.48s\n' "$msg"
    exit 1
fi
umask 077
set -C
export probe="$TMPDIR/hes-$$"
printf '19 23\n' > "$probe" || exit 2
printf 'D64 PARENT WRITE OK\n'
/bin/bash --noprofile --norc -c '
    read -r a b < "$probe" || exit 3
    [[ $a == 19 && $b == 23 ]] || exit 4
    printf "%s\n" "$((a+b))" >> "$probe"
' || exit 5
{ read -r a b && read -r sum; } < "$probe" || exit 6
[[ $sum == 42 ]] || exit 7
printf 'D64 CHILD APPEND SUM %s\n' "$sum"
output=$(printf '42\n' | /usr/bin/script -q /dev/null /bin/bash --noprofile --norc --noediting -i -c '
    [[ -t 0 && -t 1 && -t 2 ]] || exit 41
    for attempt in 1 2 3; do read -r -t 2 expected && break; done
    { read -r a b && read -r value; } < "$probe" || exit 42
    [[ $value == 42 && $expected == "$value" ]] || exit 43
    printf "PTYOK %s\n" "$value"
' 2>&1)
rc=$?
if [[ $rc == 0 && $output == *"PTYOK 42"* ]]; then
    printf 'D64 D71 PTY FILE OK RC 0\n'
else
    printf 'D64 D71 PTY FAIL RC %s\n' "$rc"
    exit 8
fi
