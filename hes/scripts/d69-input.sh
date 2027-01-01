export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D69 TMPFS 8M UID %s\n' "$EUID"
msg=$(/sbin/mount_tmpfs -o nosuid,nodev,noexec -s 8388608 "$TMPDIR" 2>&1)
rc=$?
printf 'D64 MOUNT RC %s %.40s\n' "$rc" "${msg: -40}"
if ((rc)); then
    printf 'D64 ERR %.48s\n' "$msg"
    exit 1
fi
read -r word <<< D69
[[ $word == D69 ]] || exit 2
printf 'D64 HERESTRING OK\n'
read -r a b <<END
19 23
END
[[ $a == 19 && $b == 23 ]] || exit 3
printf 'D64 HEREDOC SUM %s\n' "$((a+b))"
output=$(printf '19 23\n' | /usr/bin/script -q /dev/null /bin/bash --noprofile --norc --noediting -i -c '
    [[ -t 0 && -t 1 && -t 2 ]] || exit 41
    for attempt in 1 2 3; do read -r -t 2 a b && break; done
    [[ $a == 19 && $b == 23 ]] || exit 42
    printf "PTYOK %s\n" "$((a+b))"
' 2>&1)
rc=$?
if [[ $rc == 0 && $output == *"PTYOK 42"* ]]; then
    printf 'D64 D69 PTY RX 42 RC 0\n'
else
    printf 'D64 D69 PTY FAIL RC %s\n' "$rc"
    exit 1
fi
