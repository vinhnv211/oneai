#!/bin/sh
# Test double for /sbin/wifi (host tests only). Records what it was given, then
# behaves as told by the file "<this script>.mode": ok, fail or sleep.
printf '%s\n' "$@" > "$0.args"
env > "$0.env"
out=$(readlink "/proc/$$/fd/1")
printf '%s\n' "$out" > "$0.stdout"
if [ -e "/proc/$$/fd/9" ]; then echo leaked > "$0.fdleak"; else rm -f "$0.fdleak"; fi
mode=$(cat "$0.mode" 2>/dev/null)
case "$mode" in
    fail) exit 3 ;;

    sleep) sleep 30 ;;
esac
exit 0

