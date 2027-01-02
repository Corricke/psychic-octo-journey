# OctoOS build
#
# Produces os.img, a 16 MiB disk:
#   LBA 0          boot sector (with MBR partition table)
#   LBA 1-320      kernel (KERNEL_SECTORS)
#   LBA 2047       empty; the boot sector marks the disk here at every start
#   LBA 2048-      FAT16 partition (15 MiB, must match the MBR entry)
#
# "make run" boots disk.img, a copy that keeps the files saved in it: see
# update.sh for what gets onto it from a newer os.img.

KERNEL_SECTORS := 320
FAT_SECTORS    := 30720
FAT_START      := 2048

CC      := gcc
LD      := ld
NASM    := nasm
QEMU    := qemu-system-i386

# An option that only some compilers know, or nothing. (gcc needs to be told
# that there can be something in the first page of the memory.)
known = $(shell $(CC) -m32 -Werror $1 -c -x c /dev/null -o /dev/null \
                2> /dev/null && echo '$1')

# For a Pentium and everything after it; compilers tend to assume more.
CFLAGS  := -m32 -march=i586 -mtune=generic -ffreestanding -fno-pie \
           -fno-stack-protector -fno-builtin \
           -mno-mmx -mno-sse -mno-sse2 -mno-80387 \
           $(call known,--param min-pagesize=0) \
           -fno-asynchronous-unwind-tables \
           -Wall -Wextra -Wredundant-decls -O2 -g -MMD
# User programs may use floating point, but only the x87 instructions that
# every machine has. A double has more digits while it is in a register;
# excess-precision makes storing it in a variable cut it to its size.
USER_CFLAGS := $(filter-out -mno-80387,$(CFLAGS)) -ffunction-sections \
               -fexcess-precision=standard
LDFLAGS := -m elf_i386 -T kernel/linker.ld --oformat binary -nostdlib

BUILD   := build

# The same order on all computers.
files    = $(sort $(wildcard $1))

C_SRCS  := $(call files,kernel/*.c)
C_OBJS  := $(patsubst kernel/%.c,$(BUILD)/%.o,$(C_SRCS))
OBJS    := $(BUILD)/entry.o $(BUILD)/isr.o $(BUILD)/ctx.o \
           $(BUILD)/realmode.o $(C_OBJS)

# Every program links crt0 (startup) and whatever it uses of the others.
TLS        := $(patsubst %.c,$(BUILD)/%.o,$(call files,user/tls/*.c))
USER_RT    := $(patsubst %,$(BUILD)/user/%.o,crt0 lib decimal math utf8 game \
              inet http server) $(TLS)
USER_PROGS := cp wc grep head sort more edit calc sleep snake blocks net \
              ping fetch serve basic
# The interpreter for BASIC.
BASIC      := $(patsubst %.c,$(BUILD)/%.o,$(call files,user/basic/*.c))
# What reads GIF, PNG, JPEG and BMP.
PICTURE    := $(patsubst %.c,$(BUILD)/%.o,$(call files,user/picture/*.c))
# The desktop is one program made of several files.
DESKTOP    := $(patsubst %.c,$(BUILD)/%.o,$(call files,user/desktop/*.c)) \
              $(BUILD)/user/settings.o $(BASIC) $(PICTURE)
# And how the pages begin that `serve` and the window Share make.
USER_BINS  := $(patsubst %,$(BUILD)/user/%.elf,$(USER_PROGS) desktop) \
              $(BUILD)/user/server.html

# Programs in BASIC for people to read and change, a sheet and a picture.
EXAMPLES   := $(call files,examples/*.bas examples/*.sheet examples/*.bmp)
# The first page of Web, Help, one about writing pages, and the guide.
PAGES      := $(call files,web/*.html) $(BUILD)/web/guide.html
# Whom programs trust to say who a site is, and what update.sh has to know
# about older disks.
BIN        := $(USER_BINS) certificates/roots.pem versions.md5

# Small examples of programs, which the tests use. Only the test image gets
# them.
SMALL_BINS := $(patsubst %,$(BUILD)/user/%.elf,hello ticker greet)
# Programs that misbehave on purpose, for the test image as well.
TEST_PROGS := $(patsubst tests/user/%.c,%,$(call files,tests/user/*.c))
TEST_TEXTS := $(BUILD)/hello.txt $(BUILD)/lorem.txt
TEST_BINS  := $(patsubst %,$(BUILD)/test/%.elf,$(TEST_PROGS))

.PHONY: all disk run run-vga run-web test pictures release clean
.DELETE_ON_ERROR:
# Keep these; make would delete them as intermediate files.
.SECONDARY: $(USER_BINS:.elf=.o) $(SMALL_BINS:.elf=.o) $(TEST_BINS:.elf=.o) \
            $(USER_RT) $(DESKTOP) $(BASIC) $(PICTURE)

all: os.img

# A disk image from the boot sector, the kernel and a filesystem ($1).
define disk_image
	@size=$$(stat -c%s $(BUILD)/kernel.bin); \
	max=$$(( $(KERNEL_SECTORS) * 512 )); \
	if [ $$size -gt $$max ]; then \
	    echo "kernel.bin is $$size bytes, exceeds $$max (bump KERNEL_SECTORS)"; \
	    exit 1; \
	fi
	cat $(BUILD)/boot.bin $(BUILD)/kernel.bin > $@.tmp
	truncate -s $$(( $(FAT_START) * 512 )) $@.tmp
	cat $1 >> $@.tmp
	mv $@.tmp $@
endef

# An os.img from before there was a disk.img may hold somebody's files.
os.img: $(BUILD)/boot.bin $(BUILD)/kernel.bin $(BUILD)/fat.img
	@if [ -e $@ ] && [ ! -e disk.img ]; then cp $@ disk.img; fi
	$(call disk_image,$(BUILD)/fat.img)

$(BUILD)/test.img: $(BUILD)/boot.bin $(BUILD)/kernel.bin \
                   $(BUILD)/fat-test.img $(BUILD)/test/oddbios.bin
	$(call disk_image,$(BUILD)/fat-test.img)

# A FAT16 filesystem with these files ($1) at the top, and these ($2) in /bin.
# The same source gives the same image, whenever and wherever it is built. So
# the day of these files isn't today, but the last one in CHANGELOG.md.
define filesystem
	rm -f $@.tmp
	truncate -s $$(( $(FAT_SECTORS) * 512 )) $@.tmp
	mkfs.fat --invariant -F 16 -n OCTOOS $@.tmp > /dev/null
	mcopy -i $@.tmp $1 ::
	mmd -i $@.tmp ::bin ::examples ::web
	mcopy -i $@.tmp $2 ::bin/
	mcopy -i $@.tmp $(EXAMPLES) ::examples/
	mcopy -i $@.tmp $(PAGES) ::web/
endef
DAY  := $(shell sed -n 's/^## .* \(20..-..-..\)$$/\1/p' CHANGELOG.md \
                2> /dev/null | head -n 1)
TIME := $(shell date -u -d "$(DAY)" +%s)
$(BUILD)/fat.img $(BUILD)/fat-test.img: export TZ := UTC0
$(BUILD)/fat.img $(BUILD)/fat-test.img: export SOURCE_DATE_EPOCH ?= $(TIME)

# The disk of the user. It starts with the windows, and Help the first time.
$(BUILD)/fat.img: $(BIN) $(EXAMPLES) $(PAGES) CHANGELOG.md Makefile | $(BUILD)
	printf 'windows yes\nhelp yes\n' > $(BUILD)/settings
	$(call filesystem,$(BUILD)/settings,$(BIN))
	mv $@.tmp $@

# The one for the tests begins with a prompt. It has more files and programs,
# also in /test.
$(BUILD)/fat-test.img: $(SMALL_BINS) $(BIN) $(EXAMPLES) $(PAGES) \
                       $(TEST_BINS) CHANGELOG.md Makefile | $(BUILD)
	echo "Hello from the OctoOS filesystem!" > $(BUILD)/hello.txt
	seq -f "line %.0f of a file big enough to span several clusters" 1 700 \
	    > $(BUILD)/lorem.txt
	$(call filesystem,$(TEST_TEXTS),$(SMALL_BINS) $(BIN))
	mmd -i $@.tmp ::test
	mcopy -i $@.tmp $(TEST_BINS) ::test/
	mv $@.tmp $@

# The guide as a page for Web. There, `C` keeps awk from caring about languages.
$(BUILD)/web/guide.html: GUIDE.md guide.awk | $(BUILD)
	@mkdir -p $(@D)
	LC_ALL=C awk -f guide.awk GUIDE.md > $@

# User programs: static ELF executables linked at USER_BASE.
$(BUILD)/user/%.o: user/%.c Makefile | $(BUILD)
	@mkdir -p $(@D)
	$(CC) $(USER_CFLAGS) -c $< -o $@

# The desktop is the largest of them, and has to leave room for others on a
# computer with 4 MB. Only what draws, reads pictures or runs programs in BASIC
# is made for speed. What is for the network has to wait anyway, except for the
# two files that do the calculating for https.
# The stack needn't be kept a multiple of 16 for anybody here, and not doing so
# saves 9 KB.
SMALL_STACK := $(or $(call known,-mpreferred-stack-boundary=2),\
                    $(call known,-mstack-alignment=4))
$(filter-out %/draw.o %/text.o %/run.o $(PICTURE),$(DESKTOP)) \
$(BUILD)/user/http.o $(BUILD)/user/inet.o $(BUILD)/user/server.o \
$(filter-out %/number.o %/cipher.o,$(TLS)): \
        USER_CFLAGS += -Os $(SMALL_STACK)

# The programs use these two files of the kernel, too.
$(BUILD)/user/utf8.o $(BUILD)/user/settings.o: $(BUILD)/user/%.o: \
        kernel/%.c Makefile | $(BUILD)
	@mkdir -p $(BUILD)/user
	$(CC) $(USER_CFLAGS) -c $< -o $@

LINK_USER = $(LD) -m elf_i386 -T user/user.ld -s -nostdlib --gc-sections \
	    $(filter %.o,$^) -o $@

$(BUILD)/user/%.elf: $(BUILD)/user/%.o $(USER_RT) user/user.ld
	$(LINK_USER)

$(BUILD)/user/server.html: user/server.html | $(BUILD)
	@mkdir -p $(@D)
	cp $< $@

$(BUILD)/user/basic.elf: $(BASIC)

$(BUILD)/user/desktop.elf: $(DESKTOP) $(USER_RT) user/user.ld
	$(LINK_USER)

$(BUILD)/test/%.o: tests/user/%.c Makefile | $(BUILD)
	@mkdir -p $(BUILD)/test
	$(CC) $(USER_CFLAGS) -Iuser -c $< -o $@

$(BUILD)/test/%.elf: $(BUILD)/test/%.o $(USER_RT) user/user.ld
	$(LINK_USER)

# This one is a window in the desktop, in the place of the files' windows.
$(BUILD)/test/form.elf: $(filter-out %/desktop/files.o,$(DESKTOP))

# And this one runs programs in BASIC.
$(BUILD)/test/shapes.elf: $(BASIC)

$(BUILD)/test/picture.elf: $(PICTURE)

# A boot sector for test_usb.py.
$(BUILD)/test/%.bin: tests/boot/%.asm | $(BUILD)
	@mkdir -p $(BUILD)/test
	$(NASM) -f bin $< -o $@

$(BUILD)/boot.bin: boot/boot.asm Makefile | $(BUILD)
	$(NASM) -f bin -DKERNEL_SECTORS=$(KERNEL_SECTORS) $< -o $@

# The map says where things are in the kernel's memory: tests/octo.py looks
# some of them up there.
$(BUILD)/kernel.bin: $(OBJS) kernel/linker.ld
	$(LD) $(LDFLAGS) -Map=$(BUILD)/kernel.map $(OBJS) -o $@

# What waits for the disk, or for somebody who types, needn't be fast itself.
$(BUILD)/fat.o $(BUILD)/shell.o: CFLAGS += -Os

$(BUILD)/%.o: kernel/%.c Makefile | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: kernel/%.asm Makefile | $(BUILD)
	$(NASM) -f elf32 $< -o $@

$(BUILD):
	mkdir -p $(BUILD)

# The disk that keeps what is saved in OctoOS. What happens to an older one,
# and when that isn't possible, is in update.sh. With 2 it can't bring the disk
# up to date, but OctoOS can be started from it.
disk: os.img
	@if [ -e disk.img ]; then \
	    QEMU="$(QEMU)" ./update.sh os.img disk.img > /dev/null || \
	        [ $$? = 2 ] ; \
	elif [ -h disk.img ]; then \
	    echo "disk.img leads to $$(readlink disk.img), which isn't there." \
	        >&2 ; \
	    exit 1 ; \
	else \
	    cp os.img disk.img.tmp && mv disk.img.tmp disk.img ; \
	fi

# mon: gives OctoOS all keys, Ctrl-C included, except for one that QEMU
# listens to itself: Ctrl-] followed by x quits.
STDIO := -serial mon:stdio -echr 0x1d

# Through this port a browser on this computer, and nobody else, gets at the
# files of OctoOS, while the window Share is open there or `serve` runs.
WEB_PORT ?= 8080
NIC := -nic user,hostfwd=tcp:127.0.0.1:$(WEB_PORT)-:80

DISPLAY_OPTION := -display none
run-vga: DISPLAY_OPTION :=
SHARE := Type 'serve'
run-vga: SHARE := Open Share
# Each dot is 2 x 2 in a window of GTK, or that would be as small as a stamp.
run-vga: export GDK_SCALE ?= 2

# QEMU doesn't start if another program has the port: then OctoOS has to do
# without it. /bin/web-port tells it which one it is, for the address that it
# shows. FAT has local time, and so do the files that mcopy puts on the disk.
# rdrand: with it, the random numbers of this computer reach OctoOS.
# (Older versions had run-web for what `run` does now.)
run run-web run-vga: disk
	@if echo quit | $(QEMU) -S -display none -serial none -monitor stdio \
	        $(NIC) > /dev/null 2>&1 ; then \
	    nic="$(NIC)" ; port=$(WEB_PORT) ; \
	    echo "$(SHARE) in OctoOS, and a browser on this computer finds its" \
	        "files at http://localhost:$(WEB_PORT)/files/" ; \
	else \
	    nic= ; port=none ; \
	    echo "The port $(WEB_PORT) can't be used, so no browser gets at the" \
	        "files of OctoOS. With another port: make $@" \
	        "WEB_PORT=$(if $(filter 9000,$(WEB_PORT)),9001,9000)" ; \
	fi ; \
	echo $$port | MTOOLS_SKIP_CHECK=1 \
	    mcopy -D o -i disk.img@@1M - ::bin/web-port 2> /dev/null ; \
	exec $(QEMU) -drive format=raw,file=disk.img -rtc base=localtime \
	    -cpu qemu32,+rdrand $(STDIO) $(DISPLAY_OPTION) $$nic

# Boot the test image in QEMU and check behaviour from the outside.
# One test: make test T=name
test: os.img $(BUILD)/test.img
	python3 tests/run.py $(BUILD)/test.img $(T)

# The pictures in README.md. Look at them before you keep them.
pictures: os.img
	python3 tests/pictures.py os.img pictures

# What people get who don't build it: build/octoos-1.0.zip, and SHA256SUMS.
# GitHub does the same for a tag: see .github/workflows/release.yml.
release: os.img
	python3 release/release.py pack $(BUILD)

# Leaves disk.img alone; delete that yourself to start afresh.
clean:
	rm -rf $(BUILD) os.img

-include $(BUILD)/*.d $(BUILD)/user/*.d $(BUILD)/user/desktop/*.d \
         $(BUILD)/user/basic/*.d $(BUILD)/user/picture/*.d \
         $(BUILD)/user/tls/*.d $(BUILD)/test/*.d
