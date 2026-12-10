#!/bin/sh
#
# Compile and run every tests/*.cmn and tests/*.bas (or the files given) and
# check the result against directives in the source's comments. A .bas file is
# first translated with cmbasic; its directives go in REM statements.
#
#   ; #Expect text        a line the program must print, in order
#   ; #ExpectError text   the run must fail with text in its error message
#   ; #ExpectAbort text   the run must stop with S9 ABORT, text in its message
#   ; #CompileError text  compiling must fail with text in its messages
#   ; #Input text         a line given to the program's input, in order;
#                         with none, the input is empty
#   ; #Data text          a line of the data file (S0 DAT), in order;
#                         with none, there is no data file
#   ; #ExpectLog text     a log entry (S1 LOG), in order, after its
#                         timestamp; with none, there must be no log
#   ; #Job file.cmn       another program (.cmn or .bas) to run as a job after this one,
#                         in order (a path relative to tests/, by
#                         convention in tests/parts/)
#   ; #Job @file          a job list given to cmn with -j (relative to
#                         tests/); each .cbc it names is compiled first
#   #TranslateError text  (.bas) translating must fail with text in its
#                         messages
#   #Warning text         (.bas) a warning cmbasic must give; with none,
#                         there must be no warnings
#
# With neither #ExpectError nor #ExpectAbort, the run must stop normally
# (ESC, exit status 0).

cd "$(dirname "$0")/.." || exit 1
CMNC=bin/cmnc
CMBASIC=bin/cmbasic
CMN=${CMN:-bin/cmn}
pass=0
fail=0

[ $# -eq 0 ] && set -- tests/*.cmn tests/*.bas

for src in "$@"; do
	[ -e "$src" ] || continue
	case $src in
	*.bas)
		cbc="${src%.bas}.cbc"
		name=$(basename "$src" .bas)
		cmn="${src%.bas}.gen"
		;;
	*)
		cbc="${src%.cmn}.cbc"
		name=$(basename "$src" .cmn)
		cmn="$src"
		;;
	esac
	translate_error=$(sed -n 's/.*#TranslateError \(.*\)$/\1/p' "$src")
	warnings=$(sed -n 's/.*#Warning \(.*\)$/\1/p' "$src")
	expect=$(sed -n 's/.*#Expect \(.*\)$/\1/p' "$src")
	run_error=$(sed -n 's/.*#ExpectError \(.*\)$/\1/p' "$src")
	run_abort=$(sed -n 's/.*#ExpectAbort \(.*\)$/\1/p' "$src")
	compile_error=$(sed -n 's/.*#CompileError \(.*\)$/\1/p' "$src")
	inputs=$(grep -c '#Input' "$src")
	input=$(sed -n 's/.*#Input\( \(.*\)\)\{0,1\}$/\2/p' "$src")
	datas=$(grep -c '#Data' "$src")
	expect_log=$(sed -n 's/.*#ExpectLog \(.*\)$/\1/p' "$src")
	problem=""

	# further jobs, compiled first
	jobs=""
	for job in $(sed -n 's/.*#Job \(.*\)$/\1/p' "$src"); do
		case $job in
		@*)
			list="tests/${job#@}"
			cbcs=$(grep -v '^;' "$list")
			jobs="$jobs -j $list"
			;;
		*.bas)
			# a BASIC job: translated to tests/....gen, then compiled
			cbcs="tests/${job%.bas}.cbc"
			jobs="$jobs $cbcs"
			if ! job_messages=$($CMBASIC -o "tests/${job%.bas}.gen" "tests/$job" 2>&1); then
				problem="translation of tests/$job failed:
$job_messages"
			fi
			;;
		*)
			cbcs="tests/${job%.cmn}.cbc"
			jobs="$jobs $cbcs"
			;;
		esac
		for job_cbc in $cbcs; do
			job_src="${job_cbc%.cbc}.cmn"
			[ -f "${job_cbc%.cbc}.gen" ] && job_src="${job_cbc%.cbc}.gen"
			if ! job_messages=$($CMNC -o "$job_cbc" "$job_src" 2>&1); then
				problem="compile of $job_src failed:
$job_messages"
			fi
			rm -f "${job_cbc%.cbc}.gen"
		done
	done

	if [ "$cmn" != "$src" ]; then
		translated=$($CMBASIC -o "$cmn" "$src" 2>&1)
		status=$?
		if [ -n "$translate_error" ]; then
			if [ $status -eq 0 ]; then
				problem="translated, expected error: $translate_error"
			elif ! printf '%s' "$translated" | grep -qF "$translate_error"; then
				problem="expected translate error '$translate_error', got:
$translated"
			fi
			compile_error=skip
		elif [ $status -ne 0 ]; then
			problem="translate failed:
$translated"
		else
			found=$(printf '%s\n' "$translated" | grep -c 'warning: ')
			wanted=$(printf '%s' "$warnings" | grep -c .)
			if [ "$found" -ne "$wanted" ]; then
				problem="expected $wanted warning(s), got:
$translated"
			fi
			printf '%s\n' "$warnings" | while IFS= read -r w; do
				[ -z "$w" ] || printf '%s' "$translated" | grep -qF "$w" || echo "$w"
			done > "$cbc.missing"
			if [ -s "$cbc.missing" ]; then
				problem="${problem:+$problem
}missing warning: $(cat "$cbc.missing")"
			fi
			rm -f "$cbc.missing"
		fi
	fi
	skip_run=""
	if [ "$compile_error" = skip ] || { [ "$cmn" != "$src" ] && [ -n "$problem" ]; }; then
		skip_run=1
	else
		messages=$($CMNC -o "$cbc" "$cmn" 2>&1)
		status=$?
	fi
	if [ -n "$skip_run" ]; then
		:
	elif [ -n "$compile_error" ]; then
		if [ $status -eq 0 ]; then
			problem="compiled, expected error: $compile_error"
		elif ! printf '%s' "$messages" | grep -qF "$compile_error"; then
			problem="expected compile error '$compile_error', got:
$messages"
		fi
	elif [ $status -ne 0 ]; then
		problem="compile failed:
$messages"
	elif [ -z "$problem" ]; then
		rm -f "$cbc.log" "$cbc.dat"
		if [ "$datas" -gt 0 ]; then
			sed -n 's/.*#Data\( \(.*\)\)\{0,1\}$/\2/p' "$src" > "$cbc.dat"
		fi
		if [ "$inputs" -gt 0 ]; then
			actual=$(printf '%s\n' "$input" | $CMN -l "$cbc.log" -d "$cbc.dat" "$cbc" $jobs 2>"$cbc.err")
		else
			actual=$($CMN -l "$cbc.log" -d "$cbc.dat" "$cbc" $jobs 2>"$cbc.err" </dev/null)
		fi
		status=$?
		errors=$(cat "$cbc.err")
		if [ -f "$cbc.log" ]; then
			# every entry starts with a local ISO 8601 timestamp and a space
			bad=$(grep -cvE '^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2} ' "$cbc.log")
			log=$(sed 's/^[^ ]* //' "$cbc.log")
			if [ "$bad" -ne 0 ]; then
				problem="log entries without a timestamp:
$(cat "$cbc.log")"
			elif [ "$log" != "$expect_log" ]; then
				problem="log differs
--- expected
$expect_log
--- actual
$log"
			fi
		elif [ -n "$expect_log" ]; then
			problem="no log written"
		fi
		rm -f "$cbc.err" "$cbc.log" "$cbc.dat"
		if [ "$actual" != "$expect" ]; then
			problem="${problem:+$problem
}output differs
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

	[ "$cmn" = "$src" ] || rm -f "$cmn"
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
