#!/bin/bash
# the checks that need no console: the USB driver against a simulated controller, the memory card's conversation,
# the CD controller, the XA/CD-DA re-encoder and the .cue reader. The last four run under -fsanitize=address,undefined
set -e
cd "$(dirname "$0")"; T=$(mktemp -d); trap 'rm -rf $T' EXIT
gcc -O1 -g -Wall -no-pie -fno-pie -DUSB_TEST '-DBIG=' -Isrc -o $T/usb tests/test_usb.c src/usb.c && $T/usb
gcc -Wall -fsanitize=address,undefined -Isrc -o $T/mc tests/test_mc.c src/mc.c && $T/mc
gcc -O1 -g -Wall -fsanitize=address,undefined -Isrc -o $T/cd tests/test_cd.c src/cd.c && $T/cd
gcc -O1 -g -Wall -fsanitize=address,undefined -Isrc -o $T/xa tests/test_xa.c src/xa.c && $T/xa
gcc -O1 -g -Wall -fsanitize=address,undefined -Isrc -o $T/cue tests/test_cue.c src/cue.c && $T/cue
