#!/bin/sh
# Builds host/build/SimRacePro2.exe on Linux with mingw-w64. Run `npm run build` first.
set -e
cd "$(dirname "$0")"
mkdir -p build
x86_64-w64-mingw32-windres --codepage=65001 host.rc -O coff -o build/host.res.o
x86_64-w64-mingw32-g++ -std=c++20 -O2 -Wall -municode -mwindows -static -s \
  main.cpp server.cpp telemetry.cpp usb.cpp build/host.res.o -o build/SimRacePro2.exe \
  -lws2_32 -lbcrypt -lcrypt32 -lhid -lsetupapi -lwinmm -lole32 -luuid
