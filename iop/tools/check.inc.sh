# Functions of the check scripts (sourced). NAME = name of the run (iop/build/NAME).
FAIL=0
bad() { echo "$NAME: FAIL: $*"; FAIL=1; }
# mark TEXT...: each text is in the log
mark() {
	for m in "$@"; do
		if grep -a -q -F -- "$m" "$IOP/build/$NAME/live/live.log"; then echo "$NAME: seen: $m"; else bad "not in the log: $m"; fi
	done
}
# steps_done: all steps of the steps file ran
steps_done() { grep -q '^live: done' "$IOP/build/$NAME/live.out" || bad "steps not finished: $(tail -n 2 "$IOP/build/$NAME/live.out" | tr '\n' ' ')"; }
finish() {
	if [ $FAIL = 0 ]; then echo "$NAME: PASS (iop/build/$NAME: log.txt, live/*.png)"; else echo "$NAME: FAIL"; exit 1; fi
}
