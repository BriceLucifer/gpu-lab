#!/bin/sh
# Download the NES test ROM and the two free homebrew games used by nes/, into nes/roms/.
# They are not stored in this repository:
#   nestest      Kevin Horton's CPU test ROM (no explicit license; widely shared for emulator testing)
#   thwaite      Damian Yerrick, GPL-3.0, source: https://github.com/pinobatch/thwaite-nes
#   croom        Damian Yerrick, GPL-3.0, source: https://github.com/pinobatch/croom-nes
# Every file is checked against a SHA-256 recorded when this repository was made.
set -e
cd "$(dirname "$0")/../nes"
mkdir -p roms/nestest roms/homebrew

fetch() {   # url  destination  sha256
    if [ -f "$2" ] && [ "$(shasum -a 256 "$2" | cut -d' ' -f1)" = "$3" ]; then echo "ok   $2"; return; fi
    echo "get  $2"
    curl -sSfL --max-time 120 -o "$2.tmp" "$1"
    got=$(shasum -a 256 "$2.tmp" | cut -d' ' -f1)
    if [ "$got" != "$3" ]; then rm -f "$2.tmp"; echo "checksum mismatch for $2 (got $got)"; exit 1; fi
    mv "$2.tmp" "$2"
}

fetch https://www.qmtpro.com/~nes/misc/nestest.nes roms/nestest/nestest.nes f67d55fd6b3cf0bad1cc85f1df0d739c65b53e79cecb7fea8f77ec0eadab0004
fetch https://www.qmtpro.com/~nes/misc/nestest.log roms/nestest/nestest.log 627c8e180b1a924dfa705c5dc6958fad7ab75a62de556173caf880ccc1337540
fetch https://github.com/pinobatch/thwaite-nes/releases/download/v0.04/thwaite.nes roms/homebrew/thwaite.nes a2df24d9c9f72e56c2fdc4c703becc47a5700ad0158da8208247635ebeb3779c
fetch https://github.com/pinobatch/croom-nes/releases/download/v0.02a/croom.nes roms/homebrew/croom.nes 2ce17df1ad66a8a0533c0a8739f5b5ebe275c264924bbe350c42c5ac0394f20e
echo "ROMs ready in nes/roms/"
