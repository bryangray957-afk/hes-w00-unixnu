# Only inspect device names. Never open a device for input.
export LC_ALL=C
shopt -s nullglob
probe_tmp() {
    local dir=$1 msg
    if [[ ! -d $dir ]]; then printf MISSING; return; fi
    msg=$(export TMPDIR="$dir"; { read -r word <<< D66 && [[ $word == D66 ]]; } 2>&1)
    if [[ $? == 0 ]]; then printf OK; return; fi
    case $msg in
        *'Read-only file system'*) printf RO;;
        *'Permission denied'*) printf DENIED;;
        *'No space left'*) printf FULL;;
        *'No such file'*) printf ENOENT;;
        *) printf ERR;;
    esac
}
printf 'D64 D66 TMP %s PRIVATE %s VAR %s\n' "$(probe_tmp /tmp)" "$(probe_tmp /private/tmp)" "$(probe_tmp /private/var/tmp)"
nodes=()
for name in console tty ptmx kbd keyboard mouse; do
    [[ -c /dev/$name ]] && nodes+=("$name")
done
printf 'D64 CHAR %s\n' "${nodes[*]:-NONE}"
serial=(/dev/cu.* /dev/tty.* /dev/ttyUSB* /dev/ttyS[0-9]*)
printf 'D64 SERIAL %s %.34s\n' "${#serial[@]}" "${serial[0]:-NONE}"
input=(/dev/input/* /dev/hid* /dev/uhid* /dev/usb* /dev/kbd* /dev/keyboard*)
printf 'D64 INPUT %s %.35s\n' "${#input[@]}" "${input[0]:-NONE}"
output=$(printf '19 23\n' | /usr/bin/script -q /dev/null /bin/bash --noprofile --norc --noediting -i -c '
    [[ -t 0 && -t 1 && -t 2 ]] || exit 41
    for attempt in 1 2 3; do read -r -t 2 a b && break; done
    [[ $a == 19 && $b == 23 ]] || exit 42
    printf "PTYOK %s\n" "$((a+b))"
' 2>&1)
rc=$?
if [[ $rc == 0 && $output == *"PTYOK 42"* ]]; then
    printf 'D64 D66 PTY RX 42 RC 0\n'
else
    printf 'D64 D66 PTY FAIL RC %s\n' "$rc"
    exit 1
fi
