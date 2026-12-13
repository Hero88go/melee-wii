#!/bin/sh
# YouGame provider tests: messages (native and big-endian), Melee Unlocked's own
# parsers on the Wii's bytes (MU=<melee-unlocked checkout>), and two Wii clients
# (big-endian, under qemu-ppc) matched through yg_fixture.py.
# usage: MU=../melee-unlocked sh wii/tests/host/yg_run.sh   (from the repository's root)
set -e
MU=${MU:?set MU to a melee-unlocked checkout}
B=${B:-build/yg}; S=wii/src/slippi; T=wii/tests/host; Q="qemu-ppc -L /usr/powerpc-linux-gnu"
mkdir -p $B/bssl-ppc
for cc in gcc powerpc-linux-gnu-gcc; do
	$cc -std=gnu99 -O2 -Wall -I$T -I$S -o $B/yg_msg_test.$cc $T/yg_msg_test.c $S/so_yg_msg.c $S/so_json.c $S/so_util.c
done
$B/yg_msg_test.gcc
# Cancelled or superseded HTTP responses cannot revive searches or upload outages.
gcc -std=gnu99 -O2 -flto -fwhole-program -I$T -I$S -Ilibs/bearssl/inc \
    $T/yg_cancel_test.c -o $B/yg_cancel_test
$B/yg_cancel_test
# Ranked's best-of-3 set (so_yg_ranked.c, Melee Unlocked's Set cases), native and big-endian
for cc in gcc powerpc-linux-gnu-gcc; do
	$cc -std=gnu99 -O2 -Wall -Wextra -I$T -I$S -o $B/yg_ranked_test.$cc $T/yg_ranked_test.c $S/so_yg_ranked.c $S/so_json.c $S/so_util.c
done
$B/yg_ranked_test.gcc
$Q $B/yg_ranked_test.powerpc-linux-gnu-gcc
# Melee Unlocked's own code on what a YouGame match adds: Ranked's key and digest, chat lines, the build message
gcc -std=gnu99 -O2 -Wall -Wextra -I$T -I$S -c $S/so_mu_wire.c -o $B/so_mu_wire.o
g++ -std=c++17 -DMU_SQUAD=1 -DYOUGAME_RANKED_BRANCH=1 -I$MU/port/runtime/hle -I$MU/port/runtime -I$MU/port/third_party -I$S -I$T \
	$T/yg_mu_ext_check.cpp $B/so_mu_wire.o -o $B/yg_mu_ext_check
$B/yg_mu_ext_check
# the Online Play screen's Z: Slippi / YouGame (so_provider.c), native and big-endian
gcc -std=gnu99 -O2 -Wall -Wextra -I$S -o $B/yg_provider_test.gcc $T/yg_provider_test.c $S/so_provider.c
powerpc-linux-gnu-gcc -std=gnu99 -O2 -Wall -Wextra -I$S -o $B/yg_provider_test.ppc $T/yg_provider_test.c $S/so_provider.c
$B/yg_provider_test.gcc
$Q $B/yg_provider_test.ppc
# Both Unranked: the two searches' turns on one socket (so_dual.c), native and big-endian
gcc -std=gnu99 -O2 -Wall -Wextra -I$S -o $B/yg_dual_test.gcc $T/yg_dual_test.c $S/so_dual.c
powerpc-linux-gnu-gcc -std=gnu99 -O2 -Wall -Wextra -I$S -o $B/yg_dual_test.ppc $T/yg_dual_test.c $S/so_dual.c
$B/yg_dual_test.gcc
$Q $B/yg_dual_test.ppc
$Q $B/yg_msg_test.powerpc-linux-gnu-gcc $B/probe.bin $B/wii_cand.json x $B/wii_relay.json
g++ -std=c++17 -I$MU/port/runtime/hle -I$MU/port/runtime -I$MU/port/third_party $T/yg_mu_check.cpp -o $B/yg_mu_check
$B/yg_mu_check $B/wii_cand.json $B/probe.bin $B/mu_cand.json $B/wii_relay.json $B/mu_relay.json
$Q $B/yg_msg_test.powerpc-linux-gnu-gcc $B/p2.bin $B/c2.json $B/mu_cand.json $B/x.json $B/mu_relay.json

for f in $(find libs/bearssl/src -name '*.c'); do
	o=$B/bssl-ppc/$(echo $f | tr / _).o
	[ -f $o ] || powerpc-linux-gnu-gcc -O2 -c -Ilibs/bearssl/inc -Ilibs/bearssl/src $f -o $o
done
powerpc-linux-gnu-gcc -std=gnu99 -O1 -I$T -I$S -Ilibs/bearssl/inc -Dso_read_file=so_read_file_unused \
	-c $T/so_platform_host.c -o $B/plat-ppc.o
powerpc-linux-gnu-gcc -std=gnu99 -O1 -Wall -I$T -I$S -Ilibs/bearssl/inc -o $B/yg_e2e $T/yg_e2e.c $T/yg_host_shim.c \
	$T/so_tcp_posix.c $B/plat-ppc.o $S/so_yg.c $S/so_ygws.c $S/so_yg_msg.c $S/so_json.c $S/so_util.c $S/so_config.c \
	$S/so_entropy.c $S/so_mm_msg.c $S/so_tls.c $S/so_tls_ta.c $S/so_ws.c $B/bssl-ppc/*.o -lpthread

SHA=$(printf 'melee-wii test build' | sha256sum | cut -d' ' -f1)
rm -rf $B/r1 $B/r2 $B/pf; mkdir -p $B/r1/slippi $B/r2/slippi
python3 $T/yg_fixture.py $MU --portfile $B/pf --log $B/site.log --known $SHA &
FX=$!
trap 'kill $FX' EXIT
while [ ! -s $B/pf ]; do sleep 0.2; done
P=$(cat $B/pf)
YG_ROOT=$B/r1 $Q $B/yg_e2e http://127.0.0.1:$P 41001 $SHA > $B/c1.out 2>&1 &
C1=$!
YG_ROOT=$B/r2 $Q $B/yg_e2e http://127.0.0.1:$P 41002 $SHA > $B/c2.out 2>&1 || true
wait $C1 || true
grep -h "MATCHED\|ERROR\|path:" $B/c1.out $B/c2.out
grep -q MATCHED $B/c1.out && grep -q MATCHED $B/c2.out && echo "yg e2e: ok"

# Direct: each names the other's YouGame code (the fixture's WII#n, by sign-in order)
O1=$(grep -o "opponent=wii[0-9]*" $B/c1.out | grep -o "[0-9]*$")
O2=$(grep -o "opponent=wii[0-9]*" $B/c2.out | grep -o "[0-9]*$")
YG_ROOT=$B/r1 $Q $B/yg_e2e http://127.0.0.1:$P 41001 $SHA direct "WII#$O1" > $B/c1.out 2>&1 &
C1=$!
YG_ROOT=$B/r2 $Q $B/yg_e2e http://127.0.0.1:$P 41002 $SHA direct "WII#$O2" > $B/c2.out 2>&1 || true
wait $C1 || true
grep -q MATCHED $B/c1.out && grep -q MATCHED $B/c2.out && echo "yg e2e direct: ok"

# the same with every probe lost (two strict NATs): the room relay
YG_BLOCK_PUNCH=1 YG_ROOT=$B/r1 $Q $B/yg_e2e http://127.0.0.1:$P 41001 $SHA > $B/c1.out 2>&1 &
C1=$!
YG_BLOCK_PUNCH=1 YG_ROOT=$B/r2 $Q $B/yg_e2e http://127.0.0.1:$P 41002 $SHA > $B/c2.out 2>&1 || true
wait $C1 || true
grep -h "MATCHED\|ERROR\|path:" $B/c1.out $B/c2.out
grep -q "10.255.0" $B/c1.out && grep -q "10.255.0" $B/c2.out && echo "yg e2e relay: ok"

# a relayed match whose room socket is cut once: it reopens, the relay goes on
kill $FX; rm -f $B/pf
python3 $T/yg_fixture.py $MU --portfile $B/pf --log $B/site.log --drop-room-after 12 --known $SHA &
FX=$!
while [ ! -s $B/pf ]; do sleep 0.2; done
P=$(cat $B/pf)
YG_PINGS=300 YG_BLOCK_PUNCH=1 YG_ROOT=$B/r1 $Q $B/yg_e2e http://127.0.0.1:$P 41001 $SHA > $B/c1.out 2>&1 &
C1=$!
YG_PINGS=300 YG_BLOCK_PUNCH=1 YG_ROOT=$B/r2 $Q $B/yg_e2e http://127.0.0.1:$P 41002 $SHA > $B/c2.out 2>&1 || true
wait $C1 || true
grep -h "back in the room\|path:" $B/c1.out $B/c2.out
[ "$(grep -c 'back in the room' $B/c1.out $B/c2.out | grep -c ':1')" = 2 ] && echo "yg e2e reconnect: ok"
