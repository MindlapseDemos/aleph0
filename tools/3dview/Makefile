demosrcdir = ../../src
libs_dir = ../../libs

demosrc = $(wildcard $(demosrcdir)/3dgfx/*.c) $(demosrcdir)/glut/miniglut.c \
		  $(demosrcdir)/gfxutil.c $(demosrcdir)/util.c $(demosrcdir)/dynarr.c \
		  $(demosrcdir)/darray.c $(demosrcdir)/rbtree.c $(demosrcdir)/treestor.c \
		  $(demosrcdir)/ts_text.c $(demosrcdir)/image.c
src = $(wildcard src/*.c) $(wildcard src/imtk/*.c) $(wildcard src/dtx/*.c) $(demosrc)
asmsrc = src/data.s
obj = $(src:.c=.o) $(asmsrc:.s=.o) $(demosrcdir)/util_s.o
dep = $(src:.c=.d)
bin = 3dview

incdir = -Isrc/imtk -Isrc/dtx -I$(demosrcdir) -I$(demosrcdir)/3dgfx \
		 -I$(demosrcdir)/glut -I$(libs_dir) -I$(libs_dir)/goat3d/include \
		 -I$(libs_dir)/imago/src
libdir = -L$(libs_dir)/goat3d -L$(libs_dir)/imago -L$(libs_dir)/assfile

warn = -pedantic -Wall
dbg = -g
def = -DNO_FREETYPE

CFLAGS = $(arch) $(warn) $(dbg) $(def) $(incdir) -MMD
LDFLAGS = $(arch) -no-pie -Wl,-rpath,. $(libdir) $(libgl) -lgoat3d -lz -lassimp \
		  -limago -lassfile -lm

cpu ?= $(shell uname -m | sed 's/i.86/i386/')
ifeq ($(cpu), x86_64)
	arch = -m32
	ASFLAGS = --32
endif

asmfmt = elf

sys ?= $(shell uname -s | sed 's/MINGW.*/mingw/')
ifeq ($(sys), mingw)
	libgl = -lopengl32 -lglu32 -lwinmm -lgdi32
	bin = 3dview.exe
	asmfmt = coff
else
	libgl = -lGL -lGLU -lX11
endif

$(bin): $(obj) imago goat3d
	$(CXX) -o $@ $(obj) $(LDFLAGS)

-include $(dep)

src/data.o: src/data.s font.glyphmap

$(demosrcdir)/util_s.o: $(demosrcdir)/util_s.asm
	nasm -f $(asmfmt) -o $@ $<

%.w32.o: %.c
	$(CC) -o $@ $(CFLAGS) -c $<

font.glyphmap:
	font2glyphmap -o $@ -size 18 -range 32-127 /usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf

.PHONY: libs
libs: imago anim mikmod goat3d

.PHONY: imago
imago:
	$(MAKE) -C $(libs_dir)/imago

.PHONY: goat3d
goat3d:
	$(MAKE) -C $(libs_dir)/goat3d

.PHONY: cleanlibs
cleanlibs:
	$(MAKE) -C $(libs_dir)/imago clean
	$(MAKE) -C $(libs_dir)/goat3d clean


.PHONY: clean
clean:
	rm -f $(obj) $(bin)

.PHONY: cleandep
cleandep:
	rm -f $(dep)


.PHONY: crosswin
crosswin:
	$(MAKE) CC=i686-w64-mingw32-gcc CXX=i686-w64-mingw32-g++ sys=mingw
