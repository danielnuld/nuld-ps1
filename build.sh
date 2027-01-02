#!/bin/bash
# ./build.sh NULD_DIR [OUT]: ps1.elf. The reader (PowerPC) goes inside the IOP module, and that inside the EE program.
set -e
N=$(cd "${1:?NULD_DIR}" && pwd)/src; O=$(realpath -m "${2:-ps1.elf}"); H=$(cd "$(dirname "$0")" && pwd)/src; D=$(mktemp -d); trap 'rm -rf $D' EXIT; cp $H/* $D; cd $D
export PS2DEV=/usr/local/ps2dev; export PS2SDK=$PS2DEV/ps2sdk; export PATH=$PATH:$PS2DEV/ee/bin:$PS2DEV/iop/bin
# llvm-objcopy is called -18 on the machine this was written on; other versions work the same
OC=$(command -v llvm-objcopy-18 || command -v llvm-objcopy-19 || command -v llvm-objcopy-16 || command -v llvm-objcopy)
[ -n "$OC" ] || { echo "llvm-objcopy not found"; exit 1; }
# aligned(16): LOADCORE takes sections aligned up to 16 bytes only. Newer gcc carries the 64 of the arrays to their section, and srxfixup then refuses the module. The arrays are copied by hand (ppc.bin to 0xA14000, which is 64-aligned) or loaded by the module loader, so their own place in the module does not matter
h(){ python3 -c "import sys;b=open(sys.argv[1],'rb').read();print('static unsigned char %s[] __attribute__((aligned(16))) = {%s};'%(sys.argv[2],','.join(map(str,b))))" $1 $2 > $2.h; }
clang --target=powerpc-unknown-elf -mcpu=440 -mno-isel -mllvm -combiner-store-merging=false -fno-slp-vectorize -msoft-float -Os -ffreestanding -fno-pic -fno-builtin -fno-delete-null-pointer-checks -Wall -c ppc.c cd.c cue.c exfat.c snd.c xa.c mc.c usb.c
ld.lld -T ppc.ld -e start ppc.o cd.o cue.o exfat.o snd.o xa.o mc.o usb.o -o ppc.elf; nm ppc.elf | grep _end; $OC -O binary -R .bss -R .stack -R .big ppc.elf ppc.bin; [ -z "$CHECK" ] || [ "$(sha256sum < ppc.bin | cut -d" " -f1)" = "$(cat $H/../ppc.sha256)" ] || { echo "not the PowerPC code tried on a console (ppc.sha256)"; echo "  expected $(cat $H/../ppc.sha256)"; echo "  got      $(sha256sum < ppc.bin | cut -d" " -f1) ($(stat -c%s ppc.bin) bytes, $(clang --version | head -1))"; echo "  ppc.sha256 depends on the compiler: see README"; exit 1; }; h ppc.bin ppc_bin
mkdir -p irx; cp irx.c ppc_bin.h imports.lst irx/
printf '#include <irx.h>\n#include <loadcore.h>\n#include <thbase.h>\n' > irx/irx_imports.h
printf 'IOP_BIN = t1.irx\nIOP_OBJS = irx.o imports.o\nall: $(IOP_BIN)\ninclude $(PS2SDK)/samples/Makefile.pref\ninclude $(PS2SDK)/samples/Makefile.iopglobal\n' > irx/Makefile
make -C irx IOP_OBJS_DIR=obj/ >make.log 2>&1 || true; (cd irx; mipsel-none-elf-gcc -nostdlib -dc -r -T$PS2SDK/iop/startup/linkfile -o t1.r obj/irx.o obj/imports.o; mipsel-none-elf-strip --strip-unneeded --remove-section=.pdr --remove-section=.comment --remove-section=.mdebug.abi32 --remove-section=.gnu.attributes t1.r; $PS2SDK/bin/srxfixup --rb --irx1 -o t1.irx t1.r); h irx/t1.irx irx_bin
sed "s/0x00100000/0x01800000/" $PS2SDK/ee/startup/linkfile > ee.ld; grep -q 0x01800000 ee.ld
mips64r5900el-ps2-elf-gcc -D_EE -O2 -G0 -Wall -ffunction-sections -fdata-sections -Wl,--gc-sections -I$PS2SDK/ee/include -I$PS2SDK/common/include -I$N -I$N/data -I. juego.c menu.c $N/{gfx,splash}.c $N/data/{logo,font,ui}_data.c -o ps1.elf -L$PS2SDK/ee/lib -Tee.ld -ldraw -lgraph -lpacket -ldma -lpatches -lm -lkernel
mips64r5900el-ps2-elf-strip ps1.elf; cp ps1.elf "$O"; ls -la "$O"