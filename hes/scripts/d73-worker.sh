umask 077
set -C
cd / || exit 0
for attempt in {1..18}; do
    [[ -s /private/tmp/reply2 ]] && exit 0
    round=1
    [[ -s /private/tmp/reply1 ]] && round=2
    request=/private/tmp/request$round
    if [[ -s $request ]] && read -r client number < "$request"; then
        [[ $number == "$round" ]] || exit 0
        printf '%s %s %s %s\n' "$$" "$PPID" "$client" "$((21*round))" > "/private/tmp/reply$round" || exit 0
        # Trigger SuccessfulExit=false once, after recording the first reply.
        if [[ $round == 1 ]]; then exit 7; fi
        exit 0
    fi
    /bin/sleep 1 || exit 0
done
exit 0
