#!/bin/bash
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
make diagnostic
cp diagnostic/ITOR.X "$tmp/TRACE.X"
cp ITOR.X ../build-run68x/run68 "$tmp/"
cp "$1" "$tmp/XMAS88.MID"
./itor "$1" "$tmp/HOST.RCP"
m68k-xelf-gcc -O2 -Wall -Wextra -specs=nano.specs -o "$tmp/MOCK.X" test_rcd.c
cd "$tmp"
cp XMAS88.MID "X  MAS.MID"
printf '%s' "-bn E:${PWD//\//\\}\XMAS88.MID" >FULL
cp XMAS88.MID LARGE.MID
truncate -s 80K LARGE.MID
mkdir bin
cp MOCK.X bin/RCP.X
printf '[environment]\npath=bin\n' >run68.ini
./run68 ITOR.X XMAS88.MID RUN.RCP
cmp HOST.RCP RUN.RCP
./run68 ITOR.X -CNT48 "X  MAS.MID" COPY.RCP
cmp HOST.RCP COPY.RCP
[[ ! -e ITOR.LOG ]]

# Trace digits: 1 init after publication, 2 begin, 3 end.
check() {
    local out before=0
    if [[ -f ITOR.LOG ]]; then
        cp ITOR.LOG previous
        before=$(wc -l <previous)
    fi
    out=$(./run68 MOCK.X "$1" "${4:-X}" 2>&1 || true)
    echo "$1 ${4:-} $out"
    [[ $out == *"rc=$2 valid=$(($2==0)) trace=$3"* ]]
    if [[ $2 == 0 || $2 == -11 ]]; then
        if (( before )); then cmp previous ITOR.LOG; else [[ ! -e ITOR.LOG ]]; fi
    else
        [[ $(wc -l <ITOR.LOG) == $((before+1)) ]]
        if (( before )); then head -n "$before" ITOR.LOG | cmp previous -; fi
        local line
        line=$(tail -1 ITOR.LOG)
        [[ $line == *" rc=$2 "*" maxfree="*" cwd="*" find_rcd=found "*" argv="* ]]
        case ${4:-} in
            D) [[ $line == "stage=open "*"input=ABSENT.MID size=-1 "*"[-bn][ABSENT.MID]"* ]] ;;
            S) [[ $line == "stage=publish-capacity "*"cap=1024 "* ]] ;;
            H) [[ $line == "stage=input-alloc "*"input=LARGE.MID size=81920 "* ]] ;;
            46) [[ $line == "stage=convert "*"detail=-7 "* ]] ;;
        esac
    fi
    if [[ $1 == bn && $2 == 0 ]]; then
        [[ $out == "rc=0 valid=1 trace=12"* ]]
    fi
    if [[ $2 == 0 && $1 == [PK] ]]; then
        [[ $out == *"panel -$1"* ]]
    else
        [[ $out != *"panel "* ]]
    fi
}
check P 0 12
check K 0 1
check K 0 1 B
check B 0 12
check R 0 0
check P 0 312 A
check P 16 0 I
check P 16 0 B
check K 16 0 I
check bn 0 12
check bn 0 12 F
check bn 0 12 Q
check bn 0 12 W
check bn 0 12 E
check bn 16 0 D
check bn 16 0 S
check bn 0 12 68
check bn 0 12 48
check bn -11 0 25
check bn 17 0 26
check bn 0 12 47
check bn 17 0 46
check bn 17 0 H
mv bin/RCP.X bin/OFF.X
./run68 MOCK.X NP X | grep 'rc=1 valid=1 trace=12'
tail -1 ITOR.LOG | grep -F 'stage=panel rc=1 ' | grep -F '[-NP][XMAS88.MID]'
./run68 ITOR.X -bn XMAS88.MID || [[ $? == 21 ]]
tail -1 ITOR.LOG | grep 'stage=find_rcd rc=21 .*find_rcd=missing'
mv ITOR.LOG saved
mkdir ITOR.LOG
./run68 ITOR.X -bn XMAS88.MID && exit 1
[[ $? == 21 ]]
# Block the current log path but allow append beside the executable.
cp ITOR.X bin/
echo previous >bin/ITOR.LOG
./run68 bin/ITOR.X -bn XMAS88.MID && exit 1
[[ $? == 21 ]]
[[ $(wc -l <bin/ITOR.LOG) == 2 ]]
head -1 bin/ITOR.LOG | grep -x previous
tail -1 bin/ITOR.LOG | grep 'stage=find_rcd rc=21 '

# Trace before opening input, including when only the PSP fallback works.
cp TRACE.X bin/ITOR.X
./run68 bin/ITOR.X -N XMAS88.MID TRACE.RCP
cmp HOST.RCP TRACE.RCP
[[ $(wc -l <bin/ITOR.LOG) == 4 ]]
tail -1 bin/ITOR.LOG | grep 'stage=main .*argv=.*ITOR.X\]\[-N\]\[XMAS88.MID\]'
rmdir ITOR.LOG
cp TRACE.X ITOR.X
mv ITOR.ENT fallback.ent
check bn -11 0 25
[[ ! -e ITOR.ENT ]]
./run68 MOCK.X bn 26 | grep "rc=17 valid=0 trace=0"
# Only a few bytes beyond the loaded image. No room for another 6 KiB.
python3 - <<'PYTEST'
import re
line = open("ITOR.ENT").read().strip()
print(line)
match = re.fullmatch(r"stage=entry mcb=([0-9A-F]{8}) end=([0-9A-F]{8}) a1=([0-9A-F]{8}) need=([0-9A-F]{8})", line)
mcb, end, a1, need = (int(x, 16) for x in match.groups())
assert mcb < need == a1 <= end and end - need < 6144
PYTEST
grep '^stage=startup ' ITOR.LOG
grep '^stage=main ' ITOR.LOG
grep '^stage=input-alloc rc=17 ' ITOR.LOG
mv ITOR.LOG tight.log
./run68 MOCK.X bn 48 | grep 'rc=0 valid=1 trace=12'
[[ $(wc -l <ITOR.LOG) == 2 ]]
grep -F '[-bn][XMAS88.MID]' ITOR.LOG | grep '^stage=main '
./run68 MOCK.X bn D | grep 'rc=16 valid=0 trace=0'
[[ $(wc -l <ITOR.LOG) == 5 ]]
sed -n '4p' ITOR.LOG | grep '^stage=main .*ABSENT.MID'
tail -1 ITOR.LOG | grep '^stage=open rc=16 detail=-'

sed -n '3p' bin/ITOR.LOG | grep '^stage=startup '
for mode in C L Z T; do
    ./run68 MOCK.X bn "$mode" | grep 'rc=0 valid=1 trace=12'
    tail -2 ITOR.LOG | head -1 | grep -E '^stage=startup len=(14|16) hex=2D626E20584D415338382E4D4944(0D21|0A21|0021)? handle=[0-9A-F]{24}'
    tail -1 ITOR.LOG | grep '^stage=main .*\[-bn\]\[XMAS88.MID\]'
done
./run68 ITOR.X || [[ $? == 20 ]]
tail -3 ITOR.LOG | head -1 | grep '^stage=startup len=0 hex= handle='
tail -1 ITOR.LOG | grep '^stage=options rc=20 '

# Linux run68 searches for the literal mixed-case stem plus lowercase .x.
# Exercise the missing name and then the exact same image under that name.
mv ITOR.ENT prior.ent
out=$(./run68 MOCK.X bn M 2>&1 || true)
echo "$out"
[[ $out == *"mode2=0 "*"len=14 tail=-bn XMAS88.MID mode0=-2"* && ! -e ITOR.ENT ]]
cp ITOR.X ItoR.x
for count in 1 2; do
    out=$(./run68 MOCK.X bn M)
    echo "$out"
    [[ $out == *"[ITOR:E]"*"mode2=0 name="*"/ItoR.x len=14 tail=-bn XMAS88.MID mode0=0"* ]]
    [[ $out == *"rc=0 valid=1 trace=12"* ]]
    [[ $(grep -c '^stage=entry' ITOR.ENT) == "$count" ]]
    tail -2 ITOR.LOG | head -1 | grep '^stage=startup len=14 '
    tail -1 ITOR.LOG | grep '^stage=main .*\[-bn\]\[XMAS88.MID\]'
done
mv ITOR.ENT saved.ent
mkdir ITOR.ENT
out=$(./run68 MOCK.X bn M)
[[ $out == *"[ITOR:E][ENT!]"*"rc=0 valid=1 trace=12"* ]]
