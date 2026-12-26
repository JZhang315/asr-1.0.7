#!/bin/bash
# All tests of the portable code; they run on a PC. The groups do not depend on each other and run at the same time.
#   tests/run.sh        summary          V=1 tests/run.sh    every single check
cd "$(dirname "$0")"; O=$(mktemp -d); S=../src
CF="-std=gnu11 -O2 -Wall -Wextra -Wno-misleading-indentation -fsanitize=undefined,address -I$S -Iunit"
b(){ o=$1 n=$2; shift 2; gcc $CF -o $O/$o unit/$n.c "$@" -lm 2> $O/$o.cc; r=$?; grep -E 'warning|error' $O/$o.cc && echo "FAIL  $o: compiler messages"; [ $r = 0 ]; }
b echo echo $S/line_dsp.c & b tones tones $S/line_dsp.c & b calls calls -DMAX_B7=7 $S/phone_fsm.c $S/watches.c & b battery battery $S/battery.c & b cid cid $S/caller_id.c &
b progress progress $S/progress.c $S/line_dsp.c & b ag ag $S/ag.c & b voice voice $S/voice.c $S/rate.c $S/line_dsp.c $S/caller_id.c $S/delay.c & b delay delay -DLD_LEC_TAPS=256 $S/voice.c $S/rate.c $S/line_dsp.c $S/caller_id.c $S/delay.c & b bridge4_ bridge -DMAX_B7=4 $S/*.c & b bridge7_ bridge -DMAX_B7=7 $S/*.c & wait
names=(); pids=()
r(){ names+=("$1"); shift; "$@" > $O/${names[-1]}.log 2>&1 & pids+=($!); }
for i in 0 1 2; do r echo$i $O/echo $i; r delay$i $O/delay $i; r bridge4_$i.4 $O/bridge4_ $i; r bridge7_$i.7 $O/bridge7_ $i; done
for t in tones calls battery cid progress voice ag; do r $t $O/$t; done
./sim/run.sh > $O/sim.txt 2>&1 & sp=$!
bad=0; for i in ${!pids[@]}; do wait ${pids[$i]} || bad=1; done
for n in ${names[@]}; do if [ -n "$V" ]; then cat $O/$n.log; else grep -E '^FAIL|runtime error|ERROR: Addr' $O/$n.log; grep '^==' $O/$n.log | sed "s/^==/== $n:/" || true; grep -q '^==' $O/$n.log || { echo "== $n: CRASHED"; tail -20 $O/$n.log; }; fi; done
c=$(cat $O/*.log | grep -cE '^(ok  |FAIL)'); f=$(cat $O/*.log | grep -c '^FAIL')
wait $sp || bad=1; cat $O/sim.txt; n=$(grep -oE '[0-9]+ checks' $O/sim.txt | awk '{s+=$1} END {print s}'); echo; echo "$((c+n)) checks, $((f+$(grep -c '^FAIL' $O/sim.txt))) failed"; [ $bad = 0 ] && [ $f = 0 ]
