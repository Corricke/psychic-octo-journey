# OctoOS build
#
# Produces os.img, a 16 MiB disk:
#   LBA 0          boot sector (with MBR partition table)
#   LBA 1-320      kernel (KERNEL_SECTORS)
#   LBA 2047       empty; the boot sector marks the disk here at every start
#   LBA 2048-      FAT16 partition (15 MiB, must match the MBR entry)
#
# "make run" boots disk.img, a copy that keeps the files saved in it: only
# the kernel, what is in /bin, README.md and what nobody has changed in
# /examples and /web are brought up to date.

KERNEL_SECTORS := 320
FAT_SECTORS    := 30720
FAT_START      := 2048

CC      := gcc
LD      := ld
NASM    := nasm
QEMU    := qemu-system-i386

# For a Pentium and everything after it; compilers tend to assume more.
CFLAGS  := -m32 -march=i586 -mtune=generic -ffreestanding -fno-pie \
           -fno-stack-protector -fno-builtin \
           -mno-mmx -mno-sse -mno-sse2 -mno-80387 \
           --param min-pagesize=0 -fno-asynchronous-unwind-tables \
           -Wall -Wextra -Wredundant-decls -O2 -g -MMD
# User programs may use floating point, but only the x87 instructions that
# every machine has. A double has more digits while it is in a register;
# excess-precision makes storing it in a variable cut it to its size.
USER_CFLAGS := $(filter-out -mno-80387,$(CFLAGS)) -ffunction-sections \
               -fexcess-precision=standard
LDFLAGS := -m elf_i386 -T kernel/linker.ld --oformat binary -nostdlib

BUILD   := build

C_SRCS  := $(wildcard kernel/*.c)
C_OBJS  := $(patsubst kernel/%.c,$(BUILD)/%.o,$(C_SRCS))
OBJS    := $(BUILD)/entry.o $(BUILD)/isr.o $(BUILD)/ctx.o \
           $(BUILD)/realmode.o $(C_OBJS)

# Every program links crt0 (startup) and whatever it uses of the others.
TLS        := $(patsubst %.c,$(BUILD)/%.o,$(wildcard user/tls/*.c))
USER_RT    := $(patsubst %,$(BUILD)/user/%.o,crt0 lib decimal math utf8 game \
              inet http server) $(TLS)
USER_PROGS := hello ticker greet cp wc grep head sort more edit calc sleep \
              snake blocks net ping fetch serve basic
# The interpreter for BASIC.
BASIC      := $(patsubst %.c,$(BUILD)/%.o,$(wildcard user/basic/*.c))
# What reads GIF, PNG, JPEG and BMP.
PICTURE    := $(patsubst %.c,$(BUILD)/%.o,$(wildcard user/picture/*.c))
# The desktop is one program made of several files.
DESKTOP    := $(patsubst %.c,$(BUILD)/%.o,$(wildcard user/desktop/*.c)) \
              $(BUILD)/user/settings.o $(BASIC) $(PICTURE)
# And how the pages begin that `serve` and the window Share make.
USER_BINS  := $(patsubst %,$(BUILD)/user/%.elf,$(USER_PROGS) desktop) \
              $(BUILD)/user/server.html

# Programs in BASIC for people to read and change, and a sheet.
EXAMPLES   := $(wildcard examples/*.bas examples/*.sheet)
# The first page of Web, and one about writing pages.
PAGES      := $(wildcard web/*.html)
# Whom programs trust to say who a site is.
ROOTS      := certificates/roots.pem

# Programs that misbehave on purpose; only the test image gets them.
TEST_PROGS := $(patsubst tests/user/%.c,%,$(wildcard tests/user/*.c))
TEST_BINS  := $(patsubst %,$(BUILD)/test/%.elf,$(TEST_PROGS))

.PHONY: all disk run run-vga run-web test clean
.DELETE_ON_ERROR:
# Keep these; make would delete them as intermediate files.
.SECONDARY: $(USER_BINS:.elf=.o) $(TEST_BINS:.elf=.o) $(USER_RT) $(DESKTOP) \
            $(BASIC) $(PICTURE)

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

# The normal filesystem plus the test programs in /test.
$(BUILD)/fat-test.img: $(BUILD)/fat.img $(TEST_BINS)
	cp $< $@.tmp
	mmd -i $@.tmp ::test
	mcopy -i $@.tmp $(TEST_BINS) ::test/
	mv $@.tmp $@

# FAT16 filesystem populated with starter files and user programs.
$(BUILD)/fat.img: README.md $(USER_BINS) $(ROOTS) $(EXAMPLES) $(PAGES) \
                  Makefile | $(BUILD)
	truncate -s $$(( $(FAT_SECTORS) * 512 )) $@.tmp
	mkfs.fat -F 16 -n OCTOOS $@.tmp > /dev/null
	echo "Hello from the OctoOS filesystem!" > $(BUILD)/hello.txt
	seq -f "line %.0f of a file big enough to span several clusters" 1 700 \
	    > $(BUILD)/lorem.txt
	mcopy -i $@.tmp README.md $(BUILD)/hello.txt $(BUILD)/lorem.txt ::
	mmd -i $@.tmp ::bin ::examples ::web
	mcopy -i $@.tmp $(USER_BINS) $(ROOTS) ::bin/
	mcopy -i $@.tmp $(EXAMPLES) ::examples/
	mcopy -i $@.tmp $(PAGES) ::web/
	mv $@.tmp $@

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
$(filter-out %/draw.o %/text.o %/run.o $(PICTURE),$(DESKTOP)) \
$(BUILD)/user/http.o $(BUILD)/user/inet.o $(BUILD)/user/server.o \
$(filter-out %/number.o %/cipher.o,$(TLS)): \
        USER_CFLAGS += -Os -mpreferred-stack-boundary=2

# The programs use these two files of the kernel, too.
$(BUILD)/user/utf8.o $(BUILD)/user/settings.o: $(BUILD)/user/%.o: \
        kernel/%.c Makefile | $(BUILD)
	@mkdir -p $(BUILD)/user
	$(CC) $(USER_CFLAGS) -c $< -o $@

LINK_USER = $(LD) -m elf_i386 -T user/user.ld -s -nostdlib --gc-sections \
	    --no-warn-rwx-segments $(filter %.o,$^) -o $@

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

# An OctoOS that is running from disk.img would not notice the changes and
# ruin the filesystem. QEMU doesn't start (and with -S it doesn't run
# anything) if another QEMU has the disk. If something else is wrong with
# it, that says nothing about the disk, so better leave that alone too.
TRY_DISK = echo quit | $(QEMU) -S -display none -serial none -monitor stdio \
	       -drive format=raw,file=disk.img 2>&1

is_there = mdir -i disk.img@@1M ::$1 > /dev/null 2>&1

# How many KB are missing on disk.img for this OctoOS, which may be larger than
# the one there? mcopy deletes the old file before it writes the new one, and
# the disk has clusters of 2 KB. What gets smaller doesn't count, as it may come
# after one that gets larger.
clusters = ($$($1 | wc -c) + 2047) / 2048
define find_missing
missing=0 ; \
	    for file in README.md $(USER_BINS) $(ROOTS) ; do \
	        name=bin/$${file##*/} ; [ $$file != README.md ] || name=$$file ; \
	        more=$$(( $(call clusters,cat $$file) - $(call clusters, \
	            mcopy -i disk.img@@1M ::$$name - 2>/dev/null) )) ; \
	        [ $$more -le 0 ] || missing=$$((missing + 2 * more)) ; \
	    done ; \
	    free=$$(mdir -i disk.img@@1M :: | tail -n 2 | tr -dc 0-9) ; \
	    missing=$$((missing - free / 1024))
endef

# What "Keep This Page" in Web adds to the start page is such a line.
LINK := /^<li><a href="[^"]*">.*<\/a>$$/

# Is the file $1 of disk.img an older version of $2, apart from such lines? They
# are in $$kept then. $$old is its text, with a point behind it, as the shell
# drops empty lines at the end.
is_older = old=$$(mcopy -i disk.img@@1M ::$1 - 2>/dev/null ; echo .) ; \
	   kept=$$(printf %s "$$old" | LC_ALL=C sed -n '$(LINK)p') ; \
	   sum=$$(printf %s "$${old%.}" | LC_ALL=C sed '$(LINK)d' | md5sum) && \
	   grep -q "^$${sum%% *}  $1$$" versions.md5 && \
	   ! md5sum $2 | grep -q "^$${sum%% *} "

# The file $1, with $$kept at the end of its first list.
with_kept = sed '/^<\/ul>/,$$d' $1 ; \
	    printf '%s\n' "$$kept" ; \
	    sed -n '/^<\/ul>/,$$p' $1

# Those of the files ($2) that the folder $1 of disk.img doesn't have, or only
# as an earlier OctoOS has brought them: such a one comes back if there is no
# room for the newest. All else that is there may be somebody's own by now, even
# if it isn't a folder. When mcopy reads from a pipe, only its words tell that
# something has gone wrong.
define add_files
mmd -D s -i disk.img@@1M ::$1 > /dev/null 2>&1 ; \
	    if $(call is_there,$1/.) || ! $(call is_there,$1) ; then \
	        for file in $2 ; do \
	            name=$1/$${file##*/} ; old= ; kept= ; \
	            if ! $(call is_there,$$name) || \
	               { $(call is_older,$$name,$$file) ; } ; then \
	                if [ ! "$$kept" ] ; then \
	                    mcopy -D o -i disk.img@@1M $$file ::$1/ ; \
	                else \
	                    ! { $(call with_kept,$$file) ; } | \
	                        mcopy -D o -i disk.img@@1M - ::$$name 2>&1 | \
	                        grep . ; \
	                fi || { \
	                    echo "There is no room for /$$name on disk.img." ; \
	                    [ ! "$$old" ] || printf %s "$${old%.}" | \
	                        mcopy -D o -i disk.img@@1M - ::$$name ; \
	                } ; \
	            fi ; \
	        done ; \
	    fi
endef

# mtools takes a FAT that uses the last cluster for damaged: SKIP_CHECK.
disk: os.img
	@if [ -e disk.img ]; then \
	    said=$$($(TRY_DISK)) || { \
	        case "$$said" in \
	        *'" lock'*) echo "disk.img is in use:" \
	                         "shut down that OctoOS first." ;; \
	        *) echo "$$said" ;; \
	        esac ; \
	        exit 1 ; \
	    } ; \
	    export MTOOLS_SKIP_CHECK=1 ; \
	    $(find_missing) ; \
	    if [ $$missing -gt 0 ] ; then \
	        echo "disk.img has $$missing KB too little room for the new" \
	             "OctoOS, so the one on it stays as it is. Delete something" \
	             "there, empty the trash, shut down and start it again." ; \
	        exit ; \
	    fi ; \
	    dd if=os.img of=disk.img bs=512 count=$(FAT_START) conv=notrunc \
	        status=none && \
	    { mmd -D s -i disk.img@@1M ::bin 2>/dev/null || true; } && \
	    mcopy -D o -i disk.img@@1M $(USER_BINS) $(ROOTS) ::bin/ && \
	    mcopy -D o -i disk.img@@1M README.md :: || \
	        echo "Not all of /bin and README.md on disk.img could be updated." ; \
	    $(call add_files,examples,$(EXAMPLES)) ; \
	    $(call add_files,web,$(PAGES)) ; \
	else \
	    cp os.img disk.img ; \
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
test: $(BUILD)/test.img
	python3 tests/run.py $(BUILD)/test.img $(T)

# Leaves disk.img alone; delete that yourself to start afresh.
clean:
	rm -rf $(BUILD) os.img

-include $(BUILD)/*.d $(BUILD)/user/*.d $(BUILD)/user/desktop/*.d \
         $(BUILD)/user/basic/*.d $(BUILD)/user/picture/*.d \
         $(BUILD)/user/tls/*.d $(BUILD)/test/*.d
