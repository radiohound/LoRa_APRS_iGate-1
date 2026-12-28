#!/bin/sh
# sh test/lacf_host/run.sh [vectors_hb3_v2.txt from moricef/aprs-compression-proposal]
set -e
cd "$(dirname "$0")/../.."
S=lib/LacfFrame/src
T=$(mktemp -d)
for f in hb3 hbi hbc; do cc -w -DHB_FAST -c $S/$f.c -o $T/$f.o; done
c++ -std=c++17 -Wall -I$S $S/lacf_link.cpp test/lacf_host/test.cpp $T/*.o -o $T/test
$T/test "$@"
rm -rf $T
