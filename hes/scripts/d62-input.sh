printf 'D62 STDIN PID %s\n' "$$"
result=$(/bin/echo 19 23 | (read -r a b && printf '%s' "$((a + b))"))
rc=$?
printf 'D62 PID %s PIPE %s RC %s\n' "$$" "$result" "$rc"
[[ "$result" == 42 && "$rc" == 0 ]]
