# How OctoOS is made

For whoever wants to build, test or change OctoOS, or write a program for it in
C. How to use it is in the [guide](GUIDE.md), and what to know before you send a
change in [CONTRIBUTING.md](CONTRIBUTING.md).

- [Building and running](#building-and-running)
- [Testing](#testing)
- [Design](#design): boot, kernel, files, network, desktop
- [Writing programs](#writing-programs)
- [What stays as it is](#what-stays-as-it-is)
- [Older disks](#older-disks)
- [A larger disk](#a-larger-disk)
- [Making a release](#making-a-release)
- [Other computers than QEMU](#other-computers-than-qemu)
- [The files of the source](#the-files-of-the-source)

## Building and running

It takes a compiler for 32-bit x86 (gcc on x86-64 Linux has that), NASM, GNU
make, `dosfstools` and `mtools`. Running and testing need QEMU
(`qemu-system-i386`), testing also Python 3 and the program `openssl`. All of
this has been tried on Ubuntu 24.04; on another system, use the container.

```sh
make                # os.img, the disk of the user
make build/test.img # the one for the tests
make CC=clang       # with another compiler
make run-vga        # QEMU with a window, and the command line in the terminal
make run            # QEMU without a window
make pictures       # takes those for the texts anew, from OctoOS itself
make clean          # removes what was built, but not disk.img with your files
```

`make run` and `make run-vga` start `disk.img`, a copy of `os.img` that keeps
what is saved in OctoOS. For a newer `os.img`, `update.sh` brings it up to date:
see [Older disks](#older-disks). [From the source](GUIDE.md#from-the-source) in
the guide has the other port, the size of the window and the sound. Share knows
the port from the file `/bin/web-port`, which is written at each start.

`os.img` has what is for the user, and the lines `windows yes` and `help yes` in
`/settings`. The second one is for the first start: the desktop takes it out,
and then opens *Help*. `build/test.img` begins with a prompt and has more:
`hello.txt`, `lorem.txt`, the small programs `hello`, `ticker` and `greet`, and
those in `/test`, most of which misbehave on purpose.

gcc 13 and clang 18 build it without warnings, with the linkers of GNU and of
LLVM. The code of gcc is smaller, and all tests run with that. Options that only
some compilers know are only given to those (`known` in the Makefile asks the
compiler).

The guide in OctoOS, `/web/guide.html`, is made from `GUIDE.md` by `guide.awk`.
That knows the Markdown which is used there, and no more: a test compares the
two texts.

**The same source gives the same `os.img`**, byte for byte, in whatever folder
and at whatever time it is built, with the same compiler, linker, `mkfs.fat` and
mtools. So anybody can check what has been released:
`cmp octoos-1.0/octoos.img os.img` then says nothing. The day of the files on
the disk isn't that of the build, but the last one in `CHANGELOG.md`, or
`SOURCE_DATE_EPOCH` if that is set.

## Testing

```sh
make test           # everything
make test T=robust  # only tests whose name contains "robust"
```

The tests (`tests/`, Python 3) start a test image in QEMU, type at the shell
over the serial port and the PS/2 keyboard, move the mouse, look at the screen,
and check the disk afterwards with `fsck.fat` and mtools. Some start the user's
disk, and one builds everything twice and compares. As many run at the same time
as there are processors; `TEST_JOBS=2 make test` runs only two.
`QEMU_ARGS="-accel kvm -cpu host"` takes a real processor, and `TEST_PART=1/2`
the first half of the tests.

No test sends anything beyond the computer it runs on: the network of OctoOS
ends at a small one written in Python, which loses, damages and makes up
packets, or at 127.0.0.1. `tests/boot/oddbios.asm` gives the BIOS habits that
real ones may have.

`python3 tests/container.py` starts the container, looks at its page in Chrome,
takes a file and brings one, and listens.

GitHub runs all of this for every push to a branch, and for pull requests from
forks (`.github/workflows/test.yml`): each in two halves, with an emulated and
with a real processor, then the container, and a build with clang. None of these
jobs may write, and they don't have any secrets.

## Design

**Boot** (`boot/boot.asm`, 512 bytes): the BIOS loads the boot sector at
`0x7C00`. It reads the kernel to `0x10000` with the LBA calls of INT 13h, trying
again if a read fails, and marks the disk that it came from, so that the kernel
can tell it from all others. It asks the BIOS for the memory map (E820), enables
the A20 line, loads a flat GDT and jumps into 32-bit protected mode at the
kernel's first instruction. There is no second stage: the kernel is in the
sectors right behind the boot sector, which is a real MBR, too.

**The disk** (16 MiB):

```
LBA 0          boot sector and partition table
LBA 1-320      kernel (flat binary, at most 160 KiB)
LBA 2047       the mark: the boot sector writes itself here at every start
LBA 2048-      FAT16 partition (15 MiB) with the files
```

**Kernel** (`kernel/`): freestanding C linked at `0x10000`, with a small entry
in assembly. It runs in ring 0 with memory mapped one to one. User programs run
in ring 3 in address spaces of their own.

- **Interrupts**: the PICs are remapped to vectors 32-47, the timer runs at 100
  Hz, and the CPU halts when there is nothing to do. An exception in the kernel
  shows the registers, says that this is a mistake in OctoOS, and a key starts
  the computer again.
- **Memory**: the kernel's heap is first-fit, at the start of the largest region
  above 1 MiB (at most 8 MiB, or two fifths of the region). Processes get the
  rest, up to 64 MiB. The first 256 MiB are mapped for the kernel with 4 MiB
  pages. Each process has a page directory with a window of 4 MiB at
  `0x40000000`: program and heap from the bottom, a stack of 16 KiB at the top.
- **Processes**: ELF programs, scheduled round-robin from the timer. Each has
  its own kernel stack, and one that faults is killed. The kernel itself isn't
  preempted: a time slice that ends during a system call takes effect on the way
  back to ring 3, so files, disk and allocators need no locks.
- **Floating point**: each process has its own x87, MMX and SSE registers,
  exchanged at every switch with `fxsave`, or `fnsave` on older CPUs. An error
  that a program has unmasked kills that program. Without an FPU, a program is
  killed when it calculates with floating point, and all others run.
- **Console**: what is printed goes to VGA text mode and to the serial port
  (COM1, 115200 8N1), with the common ANSI escapes, in UTF-8. Keys from the PS/2
  keyboard and from the serial port go into one queue of 4 KiB, special ones as
  the escape sequences that a terminal sends. When that is nearly full, RTS goes
  off. If a program doesn't read for a second, what doesn't fit is dropped, to
  look for a Ctrl-C in it, and the shell doesn't run a line that has lost a part
  in this way. What is pasted is marked if the terminal can do that.
- **Single keys**: a program can read keys instead of lines, and draw on a
  second screen. Meanwhile what others print is held back, and shown afterwards
  (the last 4 KiB).
- **The screen as a picture**: one program at a time can have the screen as 512
  x 342 dots, with keys, clicks and movements from a queue. That is what the
  desktop is built on. For the monitor it is the VGA mode with 640 x 480 dots
  and a wide black border. The kernel keeps a copy of the picture and writes
  only what changes. It draws the pointer itself, so that moves on while the
  program computes. The text console goes on, and this program can look at it
  and type there. When it ends, however it does, the text is back. If it hasn't
  asked for a key or click in 5 seconds, `Ctrl-\` ends it.
- **Mouse**: PS/2, looked for only when a program takes the screen. In QEMU the
  pointer follows that of the computer around it.
- **Sound**: one tone at a time from the PC speaker, for a program in the
  foreground or for the desktop.

**Files**: only the disk that OctoOS was started from is ever used. The primary
master ATA drive has a driver (PIO, LBA28, with a flush of its cache). For any
other, the kernel goes back to real mode for a moment and lets the BIOS do it.

- FAT16 with long names, as other systems write and read them. Case is kept, and
  makes no difference, for `Ä` or `Ж` as little as for ASCII. Every file also
  has a short name, in code page 850, as with mtools.
- New contents are written before the old ones are given up, so a save that
  fails, or is cut off by a power loss, leaves the old file. Who writes a file
  gives it its contents only by closing it. Who reads one gets what it held when
  it was opened, even if it is replaced or deleted meanwhile. A program that is
  stopped or crashes doesn't save what it was still writing, but its redirected
  output is kept.
- A process has up to 16 open files, pipes or connections. It works in the
  folder where it was started, and until it ends, that can't be moved.
- **The check at the start** looks at all that is on the disk; with thousands of
  files that takes a tenth of a second. A file with two names, as a power cut
  leaves it while something is moved, gets one again. (One that was being
  renamed may have only its short name.) The two FATs are made the same, and if
  one is damaged, the other counts. The room of what was being written becomes
  free, and what has lost its name in another way is in the folder `/Found`
  under a number. A file that is too short for its size ends where its own part
  of the disk ends, and two files that share a part get one each. No file that
  could be read before is gone or different after that. If more than eight
  things are damaged, if each FAT has something that the other hasn't, or if
  something can't be read, all stays as it is, and OctoOS only tells it. In a
  folder that is damaged itself nothing can be deleted or replaced.

**Network**: drivers for Intel's 8254x and for the Realtek RTL8139, and on top
of them Ethernet, ARP, IPv4, ICMP, UDP, DHCP, and TCP with retransmission,
congestion control and listening ports. Nothing is sent, not even to ask for an
address, before a program uses the network. A task in the kernel handles packets
and timeouts; the interrupt only wakes it. What arrives is checked before it is
used, and port and sequence numbers can't be guessed.

**Random numbers** come from the clock of the CPU at each interrupt, from how
long the hardware takes to answer, and from `rdrand` if the CPU has it, mixed
with ChaCha20.

**https** (`user/tls/`) is done in the programs, not in the kernel: TLS 1.3 and
1.2 with ChaCha20-Poly1305 or AES-GCM, X25519, P-256 or P-384 for the keys, and
signatures of ECDSA or RSA with 2048 to 4096 bits. It has been compared with
other implementations in very many cases, but nobody from outside has checked
it. `/bin/roots.pem` has the 113 authorities that Mozilla accepts for its
browser. Whether a certificate has been taken back isn't checked, nor the public
lists of certificates (Certificate Transparency), nor that some authorities may
only vouch for one country. OctoOS doesn't know its time zone, so a certificate
is good for as long as its day lasts anywhere on Earth.

**System calls**: `int 0x80`, 1 to 46. The wrappers in `user/syscall.h`,
`user/inet.h` and `user/screen.h` say what each does. Pointers from programs are
checked against the page tables of the process, and a bad one makes the call
return -1.

**Shell** (`kernel/shell.c`): a part of the kernel, with a line editor, history,
Tab, pipes, redirection, scripts, and the built-in commands in one table.

**The desktop** is one program, made of all files in `user/desktop/`.

- An application is a file there that knows only `desktop.h`, which tells how it
  works, and has a line in the table in `desktop.c`. `clock.c` is a short
  example. The fonts and icons are drawings of `#` and `.` in the source.
- Nothing may hold up the others: what takes long is done in small steps in
  `run`, which the loop in `window.c` calls.
- **Undo for files** (`undo.c`) keeps one step: a list of deeds, each with the
  path before and after. A folder is known by the cluster where it begins, so
  another one of the same name is never taken for it, and a copy by a sum over
  the names, sizes, dates and places of all that is in it. Undo goes the same
  way as a move by hand, so it never replaces anything.
- **Find in a folder** (`search.c`) looks at 4 KB of a text or one entry of a
  folder at a time.
- **Save as PDF** (`print.c`, `pdf.c`): a page is drawn with the same functions
  as a window, and what they draw goes into the file, letters as letters.
- **Share** and the command `serve` are both `user/server.c`. It only answers to
  the name `localhost` and to numbers, so that a page on the web can't read the
  files through somebody's browser. New files go to `/Downloads` and nowhere
  else, and scripts in a page from the disk don't run when it is opened there.
- A button that is Ctrl with the space bar doesn't count as a click with Ctrl.
  Otherwise every drag without a mouse would be a copy.

**BASIC** (`user/basic/`) knows nothing of windows: `basic.h` says what it needs
from its host, which is a window (`program.c`) or the console (`user/basic.c`).

**Pages** in Web can be in UTF-8, ISO 8859-1 or windows-1252. Of a page with
more than 100,000 lines only the first part is shown. Pictures that were seen
stay in memory, up to 1 MB for all windows, for the way back.

## Writing programs

A program is a static ELF file linked at `0x40000000` (`user/user.ld`). It
begins in `user/crt0.c`, which passes the rest of the command line to
`main(const char *args)`, and talks to the kernel only through `int 0x80`. To
add one, write `user/name.c`, add its name to `USER_PROGS` in the Makefile, and
the build puts it into `/bin`. It needs a row in the guide's table of
[programs](GUIDE.md#programs), too: a test looks for that. This is
`user/hello.c`, which is only on the disk for the tests:

```c
#include "syscall.h"

int main(const char *args)
{
    (void)args;
    puts("Hello from ring 3!\n");
    return 0;
}
```

| Header | What is in there |
|---|---|
| `syscall.h` | the system calls: files, console, time, sound |
| `lib.h` | `malloc`, `printf` (also `%f` and `%g`), `strtod`, strings, reading lines, and `next_word` to split the arguments |
| `math.h` | `sqrt`, `pow`, `exp`, logarithms, `sin`, `atan2` and the like, off by at most one unit in the last place |
| `inet.h` | the network, and names to addresses |
| `http.h` | things from web servers, without waiting for them |
| `screen.h` | the screen as a picture, with keyboard and mouse |
| `game.h` | the text screen, keys, sound and high scores for games |

`fetch.c` and `snake.c` are larger examples. Programs can use `float`, `double`
and `long double`. They are compiled for the x87 and not for SSE, so they run on
a Pentium. From `conmode(1)` until `conmode(0)` or its end, a program in the
foreground reads single keys and has the screen to itself; with `conmode(2)`,
Ctrl-C still ends it. It should put the screen in order before `conmode(0)`,
since what others have printed follows then.

## What stays as it is

From 1.0 on, all 1.x run the programs, in C and in BASIC, that were made for
1.0, and read its disks, `/settings`, `/startup` and files, such as `.sheet`.

So the system calls keep their numbers, arguments and structures. What is new
gets a new number, and a call refuses numbers that it doesn't know.
`tests/test_stable.py` holds all of them as they are in 1.0. If Sheet ever has
to write its files in another way, the number in their first line will be a
higher one, which 1.0 refuses. What is inside the desktop can change, and so can
`user/lib.h`, which is linked into each program.

Lines in `/settings` that an OctoOS doesn't know are left alone. A folder of
this name, or a file of more than 4 KB, is never used or changed.

## Older disks

```sh
./update.sh octoos.img my-disk.img
```

brings an older disk up to date, with nothing but the new image, and `make run`,
the container and the release all use it. What it does for the user, and what it
says, is in the [guide](GUIDE.md#a-newer-octoos). It is written for any `sh`,
and uses mtools, QEMU and what every Linux and Mac has.

- It works on a copy beside the disk, and `mv` puts that in the disk's place in
  one step. Before that it reads all files from both and compares them: what is
  new has to be as on the new disk, and all else as it was. Small things are in
  the usual place for temporary files, so the disk can also be on a drive that
  has no links, such as a USB stick.
- It leaves the partition table alone (the first sector from byte 440 on), so a
  larger disk than 16 MB stays one.
- QEMU tells whether an OctoOS is running from the disk: a second one doesn't
  start from it. On a Mac, QEMU doesn't look, so `lsof` is asked there. That is
  asked once more at the very end, and the mark that the boot sector leaves at
  each start tells whether the disk was started in between.
- mtools trusts the tables on the disk. If something in them is wrong, if a file
  can't be read, or if the files don't read the same afterwards, the disk only
  gets the new boot sector and kernel, and that looks after the rest when it
  starts. On some damaged disks mtools goes round in circles, so no command may
  calculate for more than a minute.
- Whoever changes it: never two `$(...)` in one command. If Ctrl-C comes while
  the first one runs, bash doesn't end, but goes on as if the command had
  failed.
- If nothing is new, nothing is written to the disk.
- It ends with 0 if the disk is up to date, 1 if it can't be looked after now
  (in use, not a disk of OctoOS, wrong names), and 2 if it isn't up to date but
  can be started. `make run` and the container go on after 2, so that somebody
  whose disk is full can get at his files and delete some.
- If `disk.img` is a link to a place that isn't there at the moment, such as a
  drive that isn't plugged in, `make` says so and stops, and doesn't put a new
  disk there.

`versions.md5`, which is `/bin/versions.md5` on the disk, has the checksums of
all that OctoOS has ever brought and somebody may have changed: if a file on the
disk is there, it is as we brought it. Whoever changes a file in `examples/` or
`web/` adds its new checksum; a test shows the line. If a file is taken out of
OctoOS, its lines stay there, and that is what deletes it from older disks. The
guide isn't in that list: like the programs, it is always the newest.

## A larger disk

On Linux, this makes `large.img`, a disk of 64 MB, with all that is on
`my-disk.img` (with `make`, yours is called `disk.img`). Shut OctoOS down first.

```sh
cp my-disk.img large.img && truncate -s 64M large.img
printf '\0\370\1\0' | dd of=large.img bs=1 seek=458 conv=notrunc
mkfs.fat -F 16 -n OCTOOS --offset 2048 large.img
mkdir t && mcopy -s -m -i my-disk.img@@1M '::*' t/
find t -mindepth 1 -maxdepth 1 -exec mcopy -s -m -i large.img@@1M {} :: \;
rm -r t
```

The second line writes the size of the partition, 129024 sectors. `my-disk.img`
stays as it is: keep it until you have started OctoOS from `large.img` and seen
that all is there. `update.sh` keeps such a disk up to date as well.

## Making a release

1. `VERSION` in `kernel/machine.h` is the number. `README.md` and `GUIDE.md`
   repeat it in the name of the download, and a test says so if they have
   another one. Here, 1.0 is an example.
2. `CHANGELOG.md` has a section for it. Its title says "not released yet" until
   the day of the release: then write the day there, as in `## 1.0, 2027-01-31`.
3. `python3 release/release.py check v1.0` says whether something is missing.
   `make release` makes `build/octoos-1.0.zip` and `build/SHA256SUMS`, to look
   at.
4. Commit, push, and when that is green: `git tag v1.0 && git push origin v1.0`.

`.github/workflows/release.yml` does the rest: it checks the same, runs all
tests and packs the zip. Only when all of that has worked, the last job makes
the release, with the zip, `SHA256SUMS` and that section as its text. It is the
only job that may write, and it runs nothing from the repository. If something
fails there is no release: delete the tag
(`git tag -d v1.0 && git push origin :v1.0`), repair it, and tag again. That
also works while the first run still goes on: the second one ends it, and what
gets released is always what the tag names at that moment.

## Other computers than QEMU

OctoOS has only been tried in QEMU. It is written for a PC with a Pentium or
anything after it, 4 MB of memory, a BIOS (or a UEFI with "CSM") and VGA, and
for a disk with sectors of 512 bytes that this BIOS can start from. A keyboard
and a mouse on USB count as far as the BIOS makes them look like PS/2. In QEMU,
disks on USB, SATA and virtio have been tried in the same way, and a BIOS that
was made to behave oddly.

On such a disk, everything is written when a command ends, but the BIOS can't
tell a stick to empty its own memory, and while it works, a serial line without
RTS/CTS can lose input. `shutdown` can only switch off virtual machines, and
says so elsewhere.

## The files of the source

Each `.h` file says what the `.c` file of the same name offers to the others.

```
Makefile           builds the disk images, runs them and the tests
update.sh          brings an older disk up to date, with nothing but a new one
versions.md5       what OctoOS has ever brought, for older disks
examples/          programs in BASIC, a sheet and a picture, for /examples
web/               pages for Web: its start page, Help, and one about writing
                   pages
guide.awk          makes the page for the guide from GUIDE.md
certificates/      whom OctoOS believes when a site says who it is: Mozilla's
                   list as roots.pem, its licence, and what makes that list from
                   a newer one
Dockerfile         a container with QEMU and OctoOS in it,
compose.yaml       and how to run it
container/         what it does when it starts, and its pages: screen, sound,
                   and one that waits for the files
release/           release.py, which packs a release, and its START.txt
.github/workflows/ test.yml has GitHub run the tests, release.yml makes a
                   release from a tag
pictures/          those in README.md and GUIDE.md, from `make pictures`

boot/boot.asm      boot sector: disk load, E820, A20, GDT, protected mode
kernel/entry.asm   the first instructions, then kmain
kernel/kmain.c     the order in which all begins, and the banner
kernel/gdt.c       segments for ring 0 and 3, and the TSS
kernel/isr.asm     where interrupts arrive (exceptions, IRQs, int 0x80)
kernel/idt.c       IDT and PIC, who gets which interrupt, and the end of
                   programs that fault
kernel/ctx.asm     from one task to another, and into ring 3
kernel/task.c      tasks: start, end, kill, sleep, wake up, whose turn it is
kernel/elf.c       loads programs
kernel/syscall.c   the system calls
kernel/file.c      open files: console, files, pipes
kernel/frame.c     physical memory in frames of 4 KiB
kernel/paging.c    the kernel's map, and an address space for each process
kernel/fpu.c       floating-point registers: detect, save, restore
kernel/heap.c      kmalloc and kfree
kernel/vga.c       VGA text mode with ANSI escapes
kernel/gfx.c       the VGA as a picture of 512x342 dots, and the pointer on it
kernel/screen.c    who has the screen as a picture, and the events for it
kernel/serial.c    COM1
kernel/console.c   VGA and serial port in one, what is typed, kprintf
kernel/keyboard.c  PS/2 keyboard and its layouts
kernel/mouse.c     PS/2 controller and mouse, and the pointer of QEMU's window
kernel/timer.c     100 Hz, and the PC speaker
kernel/rtc.c       date and time from the clock of the computer
kernel/disk.c      finds the disk OctoOS was started from, picks its driver
kernel/ata.c       ATA PIO (primary master, LBA28)
kernel/biosdisk.c  all other disks, through the BIOS
kernel/bios.c      lends the BIOS timer, interrupts and FPU for a call
kernel/realmode.asm  to real mode and back
kernel/fat.c       FAT16: folders, reading, writing, deleting, moving, and the
                   check at the start
kernel/fatname.c   long and short file names, as they are on the disk
kernel/utf8.c      characters: UTF-8, their case, which can be typed
kernel/pci.c       finds devices on the PCI bus
kernel/e1000.c     Intel 8254x network cards
kernel/rtl8139.c   Realtek RTL8139 network card
kernel/net.c       network task, Ethernet, ARP, IPv4, ICMP, UDP
kernel/dhcp.c      gets an address from the network
kernel/tcp.c       TCP connections
kernel/random.c    numbers that can't be guessed
kernel/machine.c   date, sizes, version, settings for programs; switching off
kernel/settings.c  takes the lines of /settings apart, for the desktop as well
kernel/shell.c     the command line
kernel/string.c    mem* and str* functions
kernel/linker.ld   links the kernel as a flat binary at 0x10000
kernel/e820.h      the memory map that the boot sector got from the BIOS
kernel/io.h        ports, interrupts on and off, the CPU's clock
kernel/nic.h       what the driver of a network card has to offer

user/syscall.h     system calls
user/screen.h      the screen as a picture, keyboard, mouse, files, machine
user/user.ld       links the programs at 0x40000000
user/crt0.c        where a program begins
user/lib.c         malloc, printf, strings, line reading
user/decimal.c     doubles to decimal text and back
user/math.c        sqrt, pow, sin and other math functions
user/inet.c        starting the network, names to addresses (DNS), messages
user/http.c        addresses of web pages, and requests that never wait
user/server.c      the other end: the files for browsers, in steps that never
                   wait, for `serve` and Share; server.html: the page for that
user/tls/          what https needs:
  hash.c           SHA-256, 384 and 512, and the keys made with them
  cipher.c         AES-GCM and ChaCha20-Poly1305
  curve.c          X25519, P-256 and P-384, and checking signatures (ECDSA,
                   RSA); number.c: large numbers; random.c: random ones
  certificate.c    who a site is, and who vouches for that
  roots.c          reads whom OctoOS believes, from /bin/roots.pem
  tls.c            the encrypted connection (TLS 1.3 and 1.2)
user/edit.c        the text editor
user/game.c        what the games share: screen, keys, sound, high scores
user/basic.c       `basic`: BASIC on the console
user/basic/        the interpreter for it, which knows nothing of the console:
  basic.h          what it needs from its host, and how to run a program
  words.c          takes the text apart
  compile.c        makes steps of the statements; expression.c: of what has a
                   value
  run.c            takes these steps; mistakes.c: how it goes on when something
                   is wrong
  functions.c      the slower ones: functions, PRINT, INPUT, arrays
  files.c          OPEN and all that reads or writes; disk.c: the files for it
  picture.c        drawing and the mouse; sound.c: PLAY and all that takes time
  number.c         numbers and how they are written
  memory.c         the memory of a program, and its texts
user/picture/      from the bytes of a picture to black and white dots:
  picture.h        what it can read, and how to use it
  gif.c, jpeg.c, bmp.c, png.c with inflate.c  one for each kind of file
  dots.c           the size on the screen, and what becomes black
user/desktop/      the desktop and its applications:
  desktop.h        what the others offer to an application
  desktop.c        the icons, commands for all, and the start
  window.c         windows, the mouse, and the loop with all events
  menu.c           the menu bar, and lists that open like a menu
  dialog.c         questions, and how far long work is
  field.c          a line to type in, and the clipboard
  files.c          the windows for files; disk.c: copying, moving, deleting;
                   undo.c: what was done last, and the way back; walk.h: all
                   that is in a folder, step by step
  search.c         Find in a folder, and the window for what it finds
  where.c          the list of folders in the question for a name
  notes.c          Notes; document.c: a text with its lines and Undo
  paint.c          Paint; canvas.c: a picture with Undo; bmp.c: its files
  sheet.c          Sheet; cells.c: the cells with Undo; formula.c: reads
                   formulas and calculates; table.c: the files
  paper.c          what all three know about their file: saving, and the
                   questions
  print.c          Save as PDF, for any window; pdf.c: what is drawn, as a file
  program.c        the window in which a program in BASIC runs
  terminal.c       the text screen in a window
  web.c            Web: its window, what comes for it, and the way back
  address.c        where a link leads; keep.c: the links in the start page, and
                   new ones; history.c: the pages that were shown
  find.c           Find, for all windows with a text
  html.c           from the source of a page to what it consists of, with
                   letter.c for its letters; page.c: its lines, and drawing them
  images.c         the pictures of a page: what comes, and what is kept
  share.c          Share: a window for server.c
  settings.c       the window for settings, which writes their file
  about.c, calculator.c, clock.c, puzzle.c  the small ones
  draw.c           areas, lines and pictures; text.c: text in three fonts. Both
                   draw on the screen, and on paper for pdf.c
  font_*.c, art.c  the fonts, icons and pointers as drawings
user/*.c           the other programs

tests/octo.py      drives a QEMU machine: serial, keys, mouse, screen, disk
tests/desktop.py   finds texts on the desktop's screen, and clicks there
tests/pdf.py       reads the files of Save as PDF, and draws their pages
tests/pictures.py  takes the pictures for the texts
tests/netpeer.py   the other end of the network cable, for the tests
tests/certificates.py  sites with https, and certificates for them; insider.py:
                   somebody in between who can even change what is encrypted
tests/run.py       runs the tests
tests/container.py starts the container, looks at its pages and listens to it
tests/test_*.py    the tests
tests/user/*.c     programs for the tests, most misbehave on purpose
tests/boot/*.asm   a BIOS that misbehaves
```
