#!/bin/bash
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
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

# Trace digits: 1 init after publication, 2 begin, 3 end.
check() {
    local out
    out=$(./run68 MOCK.X "$1" "${4:-X}" 2>&1 || true)
    echo "$1 ${4:-} $out"
    [[ $out == *"rc=$2 valid=$(($2==0)) trace=$3"* ]]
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
check bn -11 0 24
check bn 17 0 25
check bn 0 12 46
check bn 17 0 45
check bn 17 0 H
mv bin/RCP.X bin/OFF.X
./run68 MOCK.X NP X | grep 'rc=1 valid=1 trace=12'
./run68 ITOR.X -bn XMAS88.MID || [[ $? == 21 ]]
for mode in C L Z T; do
    check bn 0 12 "$mode"
done
./run68 ITOR.X || [[ $? == 20 ]]

# Linux run68 searches for the literal mixed-case stem plus lowercase .x.
# Exercise the missing name and then the exact same image under that name.
out=$(./run68 MOCK.X bn M 2>&1 || true)
echo "$out"
[[ $out == *"mode2=0 "*"len=14 tail=-bn XMAS88.MID mode0=-2"* ]]
cp ITOR.X ItoR.x
for count in 1 2; do
    out=$(./run68 MOCK.X bn M)
    echo "$out"
    [[ $out == *"mode2=0 name="*"/ItoR.x len=14 tail=-bn XMAS88.MID mode0=0"* ]]
    [[ $out == *"rc=0 valid=1 trace=12"* ]]
done
