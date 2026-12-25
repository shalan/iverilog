#!/bin/sh
# Decide whether a simulation passed.
#
#     check_log.sh <log file> <pass line> [sdf]
#
# With "sdf" the log must also show that a netlist got its delays. A message of
# the simulator can follow an unfinished line of the testbench, so messages are
# looked for anywhere in a line.
#
# Distributed under the terms of the GNU General Public License, version 2
# or later, like the rest of this source tree (see COPYING).
log=$1 pass=$2 sdf=$3

count() { grep -a -o "$1" "$log" | wc -l | tr -d ' '; }
show()  { grep -a -o "$1.*" "$log" | head -5; }

violation='Timing violation: [$]'
warning='Timing check warning: '

violations=$(count "$violation")
errors=$(count 'SDF ERROR: ')
warnings=$(count 'SDF WARNING: ')
limits=$(count "$warning")
passed=$(grep -a -c -F -e "$pass" "$log")

# the last lines of the testbench
grep -a -v "$violation"'\|SDF [A-Z]*: \|'"$warning"'\|^vvp exit status' "$log" | tail -5
[ "$violations" -gt 0 ] && show "$violation"
[ "$errors" -gt 0 ] && show 'SDF ERROR: '
[ "$warnings" -gt 0 ] && show 'SDF WARNING: '
[ "$limits" -gt 0 ] && show "$warning"

result=PASSED
fail() { result=FAILED; [ -z "$1" ] || echo "error: $1"; }

if [ -n "$sdf" ]; then
  grep -a -o 'SDF SUMMARY: .*' "$log"
  grep -a -q 'SDF SUMMARY: .* [1-9][0-9]* path delays' "$log" \
    || fail "no delays were annotated; the testbench has to call \$sdf_annotate on the netlist"
  echo "timing violations: $violations, timing check warnings: $limits," \
       "SDF errors: $errors, SDF warnings: $warnings, pass line: $passed  (log: $log)"
fi
[ "$violations" -eq 0 ] && [ "$errors" -eq 0 ] || fail
[ "$passed" -gt 0 ] || fail "the testbench did not print \"$pass\""
grep -a -q '^vvp exit status 0' "$log" || fail "vvp ended with an error"
echo "$result"
[ "$result" = PASSED ]
