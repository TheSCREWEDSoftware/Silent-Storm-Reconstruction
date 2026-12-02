#!/bin/bash
# Loopback test of Main/mpNet.cpp on Linux/WSL (BSD-socket shim in StdAfx.h).
# Host + 2 clients + 1 client with wrong data hash: handshake, roster, chat relay,
# 40 MB frame integrity, rejection, clean leave.
set -e
cd "$(dirname "$0")"; B=$(mktemp -d)
cp ../../Main/mpNet.h ../../Main/mpNet.cpp StdAfx.h test.cpp "$B"/; : > "$B/winsock2.h"; : > "$B/ws2tcpip.h"
g++ -std=c++17 -O1 -I"$B" -o "$B/nettest" "$B/test.cpp" "$B/mpNet.cpp"
P=$((30000+RANDOM%10000)); cd "$B"
./nettest host $P > host.log 2>&1 & H=$!
sleep 0.5; ./nettest badclient $P > bad.log 2>&1
./nettest client $P B > b.log 2>&1 & sleep 0.3
./nettest client $P A > a.log 2>&1
wait; cat host.log a.log b.log bad.log | grep RESULT
