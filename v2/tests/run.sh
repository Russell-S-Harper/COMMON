#!/bin/sh
#
# Compile and run every tests/*.cmn (or the files given) and check the result
# against directives in the source's comments:
#
#   ; #Expect text        a line the program must print, in order
#   ; #ExpectError text   the run must fail with text in its error message
#   ; #ExpectAbort text   the run must stop with S9 ABORT, text in its message
#   ; #CompileError text  compiling must fail with text in its messages
#   ; #Input text         a line given to the program's input, in order;
#                         with none, the input is empty
#
# With neither #ExpectError nor #ExpectAbort, the run must stop normally
# (ESC, exit status 0).

cd "$(dirname "$0")/.." || exit 1
CMNC=bin/cmnc
CMN=bin/cmn
pass=0
fail=0

[ $# -eq 0 ] && set -- tests/*.cmn

for src in "$@"; do
	cbc="${src%.cmn}.cbc"
	name=$(basename "$src" .cmn)
	expect=$(sed -n 's/.*#Expect \(.*\)$/\1/p' "$src")
	run_error=$(sed -n 's/.*#ExpectError \(.*\)$/\1/p' "$src")
	run_abort=$(sed -n 's/.*#ExpectAbort \(.*\)$/\1/p' "$src")
	compile_error=$(sed -n 's/.*#CompileError \(.*\)$/\1/p' "$src")
	inputs=$(grep -c '#Input' "$src")
	input=$(sed -n 's/.*#Input\( \(.*\)\)\{0,1\}$/\2/p' "$src")
	problem=""

	messages=$($CMNC -o "$cbc" "$src" 2>&1)
	status=$?
	if [ -n "$compile_error" ]; then
		if [ $status -eq 0 ]; then
			problem="compiled, expected error: $compile_error"
		elif ! printf '%s' "$messages" | grep -qF "$compile_error"; then
			problem="expected compile error '$compile_error', got:
$messages"
		fi
	elif [ $status -ne 0 ]; then
		problem="compile failed:
$messages"
	else
		if [ "$inputs" -gt 0 ]; then
			actual=$(printf '%s\n' "$input" | $CMN "$cbc" 2>"$cbc.err")
		else
			actual=$($CMN "$cbc" 2>"$cbc.err" </dev/null)
		fi
		status=$?
		errors=$(cat "$cbc.err")
		rm -f "$cbc.err"
		if [ "$actual" != "$expect" ]; then
			problem="output differs
--- expected
$expect
--- actual
$actual"
		fi
		if [ -n "$run_error" ]; then
			if [ $status -ne 2 ] || ! printf '%s' "$errors" | grep -qF "$run_error"; then
				problem="${problem:+$problem
}expected run error '$run_error', got status $status: $errors"
			fi
		elif [ -n "$run_abort" ]; then
			if [ $status -ne 3 ] || ! printf '%s' "$errors" | grep -qF "$run_abort"; then
				problem="${problem:+$problem
}expected abort '$run_abort', got status $status: $errors"
			fi
		elif [ $status -ne 0 ]; then
			problem="${problem:+$problem
}run failed with status $status: $errors"
		fi
	fi

	if [ -z "$problem" ]; then
		pass=$((pass + 1))
		echo "pass  $name"
	else
		fail=$((fail + 1))
		echo "FAIL  $name"
		printf '%s\n' "$problem" | sed 's/^/      /'
	fi
done

echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
