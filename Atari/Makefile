# Alan 2 and Alan 3 for the Atari: engines behind include/ifengine.h
#   make test    on the Mac: the engines against the original interpreters
#   make ldg     bin/ENGINES/*/ALAN2.LDG, ALAN3.LDG and the TOS test program
#   make app     the GEM app
#   make dist    the release in Dist/
#   make clean

HOSTCC  = cc
CROSS   = /opt/cross-mint/bin/m68k-atari-mint-gcc

SRC2    = ../source2
SRC3    = ../source3
ALAN2   = arun main debug args exe inter parse rules stack decode term reverse \
          readline params sysdep glkio alan.version glkstart
OLDC    = -std=gnu89 -w -funsigned-char
INC     = -Iinclude -Iglk -Iengine
CFLAGS  = -O2 -Wall -Wextra -D_FORTIFY_SOURCE=0
SAN     = -g -O1 -fsanitize=address,undefined
# the interpreters' own switches; REVERSED only on little-endian machines
ADEFS   = -DGLK -DGARGLK -DPROGNAME=\"arun\" -DCOMPILER=\"[atari]\"
HOSTDEF = -DREVERSED

.PHONY: all test clean ldg app apptest dist
all: test

# ---- host -------------------------------------------------------------------

EOBJ2 = $(ALAN2:%=build/host/a2/%.o) build/host/a2/ifglk.o build/host/a2/ifalan2.o

build/host/a2/%.o: $(SRC2)/%.c engine/alan2fix.h engine/ifglk.h
	@mkdir -p $(@D)
	$(HOSTCC) $(SAN) $(OLDC) $(ADEFS) $(HOSTDEF) -include engine/alan2fix.h -D_FORTIFY_SOURCE=0 $(INC) -I$(SRC2) -c -o $@ $<
build/host/a2/ifglk.o: engine/ifglk.c engine/ifglk.h include/ifengine.h
	@mkdir -p $(@D)
	$(HOSTCC) $(SAN) $(CFLAGS) $(INC) -c -o $@ $<
build/host/a2/ifalan2.o: engine/ifalan2.c engine/ifglk.h
	@mkdir -p $(@D)
	$(HOSTCC) $(SAN) $(CFLAGS) $(INC) -c -o $@ $<

build/host/ifrun2: test/ifrun.c $(EOBJ2) include/ifengine.h
	$(HOSTCC) $(SAN) $(CFLAGS) -Iinclude -o $@ test/ifrun.c $(EOBJ2)

# ---- Alan 3 host ------------------------------------------------------------

ALAN3   = alan.version act actor args arun attribute checkentry class converter current \
          debug decode dictionary event exe fnmatch glkio instance inter lists literal \
          main memory msg options output params parse readline reverse rules save scan \
          score set stack state syntax sysdep syserr term types utils word compatibility \
          AltInfo Container Location ParameterPosition StateStack
OLD3    = -std=gnu99 -w -funsigned-char
A3DEFS  = -DGLK -DGARGLK -DHAVE_GARGLK -DBUILD=0
EOBJ3   = $(ALAN3:%=build/host/a3/%.o) build/host/a3/ifglk.o build/host/a3/ifalan3.o

build/host/a3/%.o: $(SRC3)/%.c engine/alan3fix.h engine/ifglk.h
	@mkdir -p $(@D)
	$(HOSTCC) $(SAN) $(OLD3) $(A3DEFS) -include engine/alan3fix.h $(INC) -I$(SRC3) -c -o $@ $<
build/host/a3/ifglk.o: engine/ifglk.c engine/ifglk.h include/ifengine.h
	@mkdir -p $(@D)
	$(HOSTCC) $(SAN) $(CFLAGS) $(INC) -c -o $@ $<
build/host/a3/ifalan3.o: engine/ifalan3.c engine/ifglk.h
	@mkdir -p $(@D)
	$(HOSTCC) $(SAN) $(CFLAGS) $(A3DEFS) $(INC) -I$(SRC3) -c -o $@ $<

build/host/ifrun3: test/ifrun.c $(EOBJ3) include/ifengine.h
	$(HOSTCC) $(SAN) $(CFLAGS) -Iinclude -o $@ test/ifrun.c $(EOBJ3)

# the original Arun 3 (plain terminal build) as the oracle
REF3    = $(filter-out glkio readline,$(ALAN3))
build/ref3/%.o: $(SRC3)/%.c test/reffix.h
	@mkdir -p $(@D)
	$(HOSTCC) $(OLDC) -DBUILD=0 -include test/reffix.h -Iglk -I$(SRC3) -c -o $@ $<
build/ref3/refrand.o: test/refrand.c
	@mkdir -p $(@D)
	$(HOSTCC) -w -DREF3 -Iglk -c -o $@ $<
build/ref3/arun: $(REF3:%=build/ref3/%.o) build/ref3/refrand.o
	$(HOSTCC) -o $@ $^ -liconv

# the original Arun 2.8 (plain terminal build) as the oracle
REF2    = arun main debug args exe inter parse rules stack decode reverse \
          params sysdep alan.version
build/ref2/%.o: $(SRC2)/%.c test/reffix.h
	@mkdir -p $(@D)
	$(HOSTCC) $(OLDC) -DREVERSED -DPROGNAME=\"arun\" -DCOMPILER=\"[ref]\" -include test/reffix.h -Iglk -I$(SRC2) -c -o $@ $<
build/ref2/refrand.o: test/refrand.c
	@mkdir -p $(@D)
	$(HOSTCC) -w -Iglk -c -o $@ $<
build/ref2/arun: $(REF2:%=build/ref2/%.o) build/ref2/refrand.o
	$(HOSTCC) -o $@ $^

GAMES2 = ../games/closet/CLOSET.ACD ../games/liny/LINY.ACD ../games/chasing/chasing.acd \
         ../games/bugged/bugged.acd ../games/sardoria/sardoria.acd

GAMES3 = "../games/Fish-Mess/Fish Mess.a3c" "../games/Room206/Room 206.a3c"

test: build/host/ifrun2 build/ref2/arun build/host/ifrun3 build/ref3/arun
	python3 test/compare.py build/host/ifrun2 build/ref2/arun $(GAMES2)
	REFFULL=1 REFARGS=-p python3 test/compare.py build/host/ifrun3 build/ref3/arun $(GAMES3)

# ---- Atari: ALAN2.LDG, ALAN3.LDG per CPU and the test program -------------------------

STACK    = /opt/cross-mint/bin/m68k-atari-mint-stack
SIZE     = /opt/cross-mint/bin/m68k-atari-mint-size
CPU_000  = -m68000
CPU_020  = -m68020-60 -msoft-float
# The toolchain's m68020-60 libraries and start-up code use the FPU, which
# many Falcons lack.  So the 020 engine is 020 code linked with the 68000
# libraries; the calling conventions agree.
LINK_000 = -m68000
LINK_020 = -m68000
LINK_V4E = -mcpu=5475
CPU_V4E  = -mcpu=5475
AFLAGS   = -O2 -fomit-frame-pointer
HDRS     = include/ifengine.h engine/ifglk.h

ldg: $(foreach c,000 020 V4E,bin/ENGINES/$(c)/ALAN2.LDG bin/ENGINES/$(c)/ALAN3.LDG) bin/IFRUN.TOS bin/IFRUN3.TOS bin/IFRUNV4E.TOS

# the Alan 2 engine for one CPU build ($(1))
define ATARI
build/$(1)/a2/%.o: $(SRC2)/%.c $(HDRS) engine/alan2fix.h
	@mkdir -p $$(@D)
	$(CROSS) $(CPU_$(1)) $(AFLAGS) $(OLDC) $(ADEFS) -include engine/alan2fix.h -D_FORTIFY_SOURCE=0 $(INC) -I$(SRC2) -c -o $$@ $$<
build/$(1)/%.o: engine/%.c $(HDRS)
	@mkdir -p $$(@D)
	$(CROSS) $(CPU_$(1)) $(AFLAGS) -Wall -Wextra $(INC) -c -o $$@ $$<
build/$(1)/ldg2.o: engine/ldgmain.c
	@mkdir -p $$(@D)
	$(CROSS) $(CPU_$(1)) $(AFLAGS) -Wall -DLDG_DESC='"Alan 2.8 (Arun), adventure interpreter engine (GPL 2)"' $(INC) -c -o $$@ $$<

# a small stack: only ldg_init() runs on it
bin/ENGINES/$(1)/ALAN2.LDG: $(ALAN2:%=build/$(1)/a2/%.o) build/$(1)/ifglk.o \
                            build/$(1)/ifalan2.o build/$(1)/ldg2.o
	@mkdir -p $$(@D)
	$(CROSS) $(LINK_$(1)) -o $$@ $$^ -lldg
	$(STACK) -S 8k $$@ >/dev/null
	$(CROSS:%gcc=%strip) -s $$@
	$(SIZE) $$@

build/$(1)/a3/%.o: $(SRC3)/%.c $(HDRS) engine/alan3fix.h
	@mkdir -p $$(@D)
	$(CROSS) $(CPU_$(1)) $(AFLAGS) $(OLD3) $(A3DEFS) -include engine/alan3fix.h $(INC) -I$(SRC3) -c -o $$@ $$<
build/$(1)/ldg3.o: engine/ldgmain.c
	@mkdir -p $$(@D)
	$(CROSS) $(CPU_$(1)) $(AFLAGS) -Wall -DLDG_DESC='"Alan 3 (Arun), adventure interpreter engine (Artistic 2)"' $(INC) -c -o $$@ $$<
build/$(1)/ifalan3.o: engine/ifalan3.c $(HDRS)
	@mkdir -p $$(@D)
	$(CROSS) $(CPU_$(1)) $(AFLAGS) -Wall -Wextra $(A3DEFS) $(INC) -I$(SRC3) -c -o $$@ $$<
bin/ENGINES/$(1)/ALAN3.LDG: $(ALAN3:%=build/$(1)/a3/%.o) build/$(1)/ifglk.o \
                            build/$(1)/ifalan3.o build/$(1)/ldg3.o
	@mkdir -p $$(@D)
	$(CROSS) $(LINK_$(1)) -o $$@ $$^ -lldg
	$(STACK) -S 8k $$@ >/dev/null
	$(CROSS:%gcc=%strip) -s $$@
	$(SIZE) $$@
endef
$(foreach c,000 020 V4E,$(eval $(call ATARI,$(c))))

TOSSRC = test/ifrun.c client/ifload.c
bin/IFRUN.TOS:    CPU = $(CPU_000)
bin/IFRUNV4E.TOS: CPU = $(CPU_V4E)
bin/IFRUN.TOS bin/IFRUNV4E.TOS: $(TOSSRC) client/ifload.h include/ifengine.h
	@mkdir -p $(@D)
	$(CROSS) $(CPU) $(AFLAGS) -Wall -Wextra -Iinclude -Iclient -s -o $@ $(TOSSRC) -lldg

bin/IFRUN3.TOS: $(TOSSRC) client/ifload.h include/ifengine.h
	@mkdir -p $(@D)
	$(CROSS) $(CPU_000) $(AFLAGS) -Wall -Wextra -DENGINE_LDG='"ALAN3.LDG"' -Iinclude -Iclient -s -o $@ $(TOSSRC) -lldg

# ---- the GEM app ------------------------------------------------------------

# 68000 and ColdFire; the 68000 program loads the engine that suits the CPU.
# Needs CF-Lib, GEMlib and libldg in the sysroot.
APPSRC   = app/main.c app/game.c app/textwin.c app/wrap.c app/charset.c \
           app/aesfix.c app/cftabs.c app/colsel.c app/recent.c app/ownfont.c app/sound.c app/clip.c \
           app/pic.c app/pictures.c client/ifload.c
APPHDRS  = $(wildcard app/*.h) client/ifload.h include/ifengine.h build/app/alan_rsc.h
APPFLAGS = -O2 -fomit-frame-pointer -Wall -Iapp -Ibuild/app -Iinclude -Iclient
APPLINK  = -Wl,--wrap=mt_wind_create_grect
APPLIBS  = -lcflib -lgem -lldg -lm
APPSTACK = 65536

app: ldg bin/ALAN.APP bin/ALANV4E.APP bin/ALAN.RSC bin/IMGLOAD.TTP bin/IMGLDV4E.TTP

# ---- pictures: the helper that runs the codecs, and the codecs -------------

# IMGLOAD.TTP (helper/imgload.c) decodes in a process of its own, so a
# broken codec cannot take the program down; small with libcmini
LIBCMINI ?= $(HOME)/Develop/tools-src/libcmini
SYSROOT   = $(shell $(CROSS) -print-sysroot)
HFLAGS    = -O2 -fomit-frame-pointer -Wall -nostdinc -I$(LIBCMINI)/include \
            -isystem $(shell $(CROSS) -print-file-name=include) \
            -idirafter $(SYSROOT)/usr/include
bin/IMGLOAD.TTP:  HCPU = $(CPU_000)
bin/IMGLOAD.TTP:  HLIB = $(LIBCMINI)/build
bin/IMGLDV4E.TTP: HCPU = $(CPU_V4E)
bin/IMGLDV4E.TTP: HLIB = $(LIBCMINI)/build/m5475
bin/IMGLOAD.TTP bin/IMGLDV4E.TTP: helper/imgload.c
	@mkdir -p bin build/helper
	$(CROSS) $(HCPU) $(HFLAGS) -c -o build/helper/$(@F).o helper/imgload.c
	$(CROSS) $(HCPU) -nostdlib -o $@ $(HLIB)/objs/crt0.o build/helper/$(@F).o -lldg -L$(HLIB) -lgcc -lcmini -lgcc
	$(CROSS:%gcc=%strip) -s $@
	$(STACK) -s --size=8192 $@

# zView's JPG and PNG codecs (needs the z-tools and libshare sources, see
# tools/build_codecs.sh)
CODECS = build/codecs/out
codecs $(CODECS)/JPG.LDG:
	tools/build_codecs.sh

# the test build: plays the game and commands named in ALAN.TST
apptest: app bin/ALANTEST.APP

bin/ALAN.RSC build/app/alan_rsc.h: tools/mkrsc.py
	@mkdir -p bin build/app
	python3 tools/mkrsc.py bin/ALAN.RSC build/app/alan_rsc.h

bin/ALAN.APP:    APPCPU = $(CPU_000)
bin/ALANTEST.APP:   APPCPU = $(CPU_000) -DALANTEST
bin/ALANV4E.APP: APPCPU = $(CPU_V4E)
bin/ALAN.APP bin/ALANTEST.APP bin/ALANV4E.APP: $(APPSRC) $(APPHDRS)
	@mkdir -p bin
	$(CROSS) $(APPCPU) $(APPFLAGS) $(APPLINK) -o $@ $(APPSRC) $(APPLIBS)
	$(CROSS:%gcc=%strip) -s $@
	$(STACK) -s --size=$(APPSTACK) $@

# ---- the release: the files in Dist/, and the same as a ZIP ----------------

VERSION  = 06
PKG      = Dist
DISTFILES = ALAN.APP ALANV4E.APP ALAN.RSC ENGINES IMGLOAD.TTP IMGLDV4E.TTP CODECS \
            COPYING.TXT FONTLIC.TXT SOURCE.ZIP
# SOURCE.ZIP holds what is needed to build it all, without games and build
# products
SRCZIP   = LICENSE COPYING readme.md CHANGES.TXT source2/*.c source2/*.h source3/*.c source3/*.h \
           Atari/Makefile \
           Atari/app Atari/client Atari/engine Atari/glk Atari/include \
           Atari/helper Atari/test Atari/tools Atari/fonts

dist: app $(CODECS)/JPG.LDG
	@mkdir -p $(PKG)/ENGINES/000 $(PKG)/ENGINES/020 $(PKG)/ENGINES/V4E $(PKG)/CODECS
	cp bin/ALAN.APP bin/ALANV4E.APP bin/ALAN.RSC bin/IMGLOAD.TTP bin/IMGLDV4E.TTP $(PKG)/
	cp $(CODECS)/*.LDG helper/CODECS.TXT helper/LGPL.TXT $(PKG)/CODECS/
	cp bin/ENGINES/000/ALAN*.LDG $(PKG)/ENGINES/000/
	cp bin/ENGINES/020/ALAN*.LDG $(PKG)/ENGINES/020/
	cp bin/ENGINES/V4E/ALAN*.LDG $(PKG)/ENGINES/V4E/
	cp fonts/FONTLIC.TXT $(PKG)/
	(cat ../LICENSE; printf '\n\n'; cat ../COPYING) | perl -pe 's/\r?\n/\r\n/' > $(PKG)/COPYING.TXT
	@rm -f $(PKG)/SOURCE.ZIP $(PKG)/ALAN_$(VERSION).ZIP
	cd .. && zip -q -r -X "Atari/$(PKG)/SOURCE.ZIP" $(SRCZIP) -x '*.DS_Store' '*__pycache__*'
	cd $(PKG) && zip -q -r -X ALAN_$(VERSION).ZIP $(DISTFILES) -x '*.DS_Store'

clean:
	rm -rf build
	rm -rf bin/ENGINES bin/IFRUN*.TOS bin/ALAN*.APP bin/ALAN.RSC
