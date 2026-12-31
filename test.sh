#!/bin/bash
# the checks that need no console: the USB driver against a simulated controller, and the memory card's conversation
set -e
cd "$(dirname "$0")"; T=$(mktemp -d); trap 'rm -rf $T' EXIT
gcc -O1 -g -Wall -no-pie -fno-pie -DUSB_TEST '-DBIG=' -Isrc -o $T/usb tests/test_usb.c src/usb.c && $T/usb
gcc -Wall -fsanitize=address,undefined -Isrc -o $T/mc tests/test_mc.c src/mc.c && $T/mc
