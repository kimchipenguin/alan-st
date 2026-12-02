#!/bin/zsh
# usage: tools/build_codecs.sh [cpu flags, default -m68000]
# Builds the zView LDG codecs (z-tools source, LGPL) that the pictures need:
# JPG (libjpeg; libexif is replaced by tools/exifstub, EXIF is only used
# for picture info) and PNG (libpng, libz). libshare first. Output:
# build/codecs/out/*.LDG (a CODECS folder next to ALAN.APP, or
# C:\GEMSYS\LDG\CODECS).
set -e
P=${0:A:h:h}
CPU=${1:--m68000}
ZT=${ZTOOLS:-$HOME/Develop/NewTOS/sdk/zview/z-tools-04805b7}
SH=${LIBSHARE:-$HOME/Develop/NewTOS/sdk/libshare/libshare-0.1.1}
CC=m68k-atari-mint-gcc
B=$P/build/codecs
rm -rf $B/obj; mkdir -p $B/obj/share $B/out
# libshare (malloc etc. as global memory, see libshare/README)
for f in libshare gl_shm calloc chdir malloc realloc sbrk; do
  $CC $CPU -O2 -fomit-frame-pointer -c $SH/$f.c -o $B/obj/share/$f.o
done
rm -f $B/obj/libshare.a
m68k-atari-mint-ar cru $B/obj/libshare.a $B/obj/share/*.o
cp $SH/libshare.h $B/obj/
# name:directory:objects:libraries
for c in JPG:jpg:jpgldg,jpgdsp:-ljpeg,-lm PNG:png:pngldg:-lpng,-lz,-lm; do
  name=${c%%:*}; r=${c#*:}; dir=${r%%:*}; r=${r#*:}; objs=${r%%:*}; libs=${r#*:}
  o=()
  for s in ${(s:,:)objs}; do
    src=$ZT/zview/plugins/$dir/$s.c; [[ -f $src ]] || src=$ZT/zview/plugins/$dir/$s.S
    $CC $CPU -O2 -fomit-frame-pointer -Wno-pointer-sign -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-implicit-function-declaration -I$ZT/common \
        -I$ZT/zview/plugins/common -I$B/obj -I$P/tools/exifstub -c $src -o $B/obj/$dir-$s.o
    o+=($B/obj/$dir-$s.o)
  done
  $CC $CPU -o $B/out/$name.LDG $o -L$B/obj -lshare -lldg ${(s:,:)libs}
  # small stack: a codec only uses its own in main() (ldg_init); its
  # functions run on the caller's stack, and every byte here is taken
  # from the memory the codec has for decoding
  m68k-atari-mint-stack -S 8k $B/out/$name.LDG >/dev/null
  m68k-atari-mint-strip -s $B/out/$name.LDG
  echo "$name.LDG $(wc -c < $B/out/$name.LDG) bytes"
done
