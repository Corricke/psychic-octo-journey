# OctoOS

A tiny command-line operating system for x86, written from scratch in C and
NASM assembly. It boots from a raw disk image on real hardware or in QEMU —
no GRUB, no libc, no dependencies beyond a compiler.

```
  OctoOS 0.3 -- x86 command-line operating system
  Type 'help' for a list of commands.

octo:/> mkdir docs
octo:/> write docs/note.txt saved to disk for real
ok
octo:/> cat docs/note.txt
saved to disk for real
octo:/> wc docs/note.txt
1 lines, 5 words, 23 bytes
octo:/> ls | wc
5 lines, 13 words, 89 bytes
octo:/> ls > files.txt
octo:/> ticker &
[4] ticker
octo:/> [tick]ps
pid  state    name
1    ready    shell *
4    ready    ticker
free frames: 16375 (65500 KiB)
octo:/> kill 4
[4] ticker killed
```

## Design

**Boot** (`boot/boot.asm`, 512 bytes): the BIOS loads the boot sector at
`0x7C00`. It reads the kernel from disk to `0x10000` using INT 13h
extensions (LBA), trying again if a read fails, queries the BIOS E820
memory map into low memory for the kernel to use later, enables the A20
line via the fast gate, loads a flat GDT, and far-jumps into 32-bit
protected mode at the kernel entry point. Single stage — no second-stage
loader; the kernel lives in the sectors right after the boot sector. The
boot sector doubles as a real MBR: its partition table points at a FAT16
partition starting at LBA 2048.

**Disk layout** (16 MiB image):

```
LBA 0          boot sector + MBR partition table
LBA 1-192      kernel (flat binary, max 96 KiB)
LBA 2048-      FAT16 partition (15 MiB) with the filesystem
```

**Kernel** (`kernel/`): freestanding 32-bit C linked at `0x10000` with a
small assembly entry stub that zeroes `.bss`. The kernel runs
identity-mapped in ring 0; user programs run paged in ring 3.

- **Interrupts**: full IDT, the 8259 PICs remapped to vectors 32–47, CPU
  exceptions in the kernel panic with a register dump. The PIT runs at
  100 Hz for timekeeping, and input is fully interrupt-driven — the CPU
  `hlt`s when idle.
- **Console**: output is mirrored to VGA text mode (`0xB8000`) and the COM1
  UART at 115200 8N1, and both understand the common ANSI escapes. Text is
  in UTF-8; the screen has the letters of Western Europe. Input
  from the PS/2 keyboard and serial RX feeds one shared ring buffer, with
  special keys as the escape sequences a terminal sends, so the machine is
  equally usable from a monitor+keyboard or a serial terminal. Programs
  read whole lines, or single keys in raw mode. Up to 4 KiB of input can
  wait to be read, and serial input beyond that waits in the UART. Only
  when a program hasn't read for a second is more dropped, to look for a
  Ctrl-C in it. The shell doesn't run a line that lost a part this way, nor
  one with characters outside ASCII, which it can't take.
- **Heap**: first-fit `kmalloc`/`kfree` with splitting and coalescing at the
  start of the largest usable E820 region above 1 MiB (at most 8 MiB, or
  half the region). Processes get the rest, up to 64 MiB.
- **Storage**: polled PIO driver for the primary-master ATA drive
  (IDENTIFY, LBA28 read/write + cache flush), and a FAT16 driver on top
  that parses the MBR partition table and the BPB. Full path and
  subdirectory support with a current working directory, plus write
  operations: create/overwrite files, delete, move and mkdir (both FAT
  copies kept in sync). New contents are written before the old ones are
  given up, so a save that fails, or is cut off by a power loss, leaves the
  old file. A file that was being moved or renamed when the power failed may
  have both its names, and the same `mv` again puts that right, or only its
  short one.
- **File names**: long ones (VFAT), up to 255 characters, as other systems
  write and read them. Their case is kept but makes no difference. Every
  file also has a short name like `LONGNA~1.TXT` and can be found by it. A
  name can't contain `"*/:<>?\|` or end in a dot or a space. A long name
  with characters outside ASCII is kept, but the file is listed by its
  short one, where `:d8` stands for a byte that can't be typed.
- **Clock**: files get the date and time of the mainboard's clock.
- **Memory protection**: paging with the first 256 MiB identity-mapped
  for the kernel (4 MiB PSE pages, supervisor-only). Each process gets
  its own page directory with a 4 MiB user window at `0x40000000`: image
  and heap from the bottom, a 16 KiB stack at the top.
- **Processes**: ring-3 user processes loaded from ELF executables on
  the filesystem, preemptively scheduled round-robin from the timer
  interrupt. Each task has its own kernel stack; the TSS switches stacks
  on ring transitions. A process that faults is killed and reaped — the
  kernel keeps running. The kernel itself is not preemptible: a timeslice
  that ends during a syscall takes effect on the way back to ring 3, so the
  filesystem, disk and allocator code needs no locks. Waiting tasks sleep
  until an interrupt or another task wakes them.
- **Floating point**: each process has its own x87, MMX and SSE registers,
  which start out clean and are exchanged at every task switch, with
  `fxsave` or on older CPUs `fnsave`. The kernel doesn't use them itself.
  An error that a program has unmasked, such as a division by zero, kills
  that program. Without an FPU, a program is killed when it calculates with
  floating point; all others run normally.
- **Files and pipes**: each process has a table of up to 16 descriptors: 0
  input, 1 output, 2 the console. Behind one is the console, a file, a pipe
  or a network connection. Files are read into memory when opened, and
  written to disk when closed (up to 1 MiB). A program that is stopped or
  crashes doesn't save the files it was still writing, but its redirected
  output is kept. It works in the directory where it was started, even if
  the shell has left that in the meantime. Until it ends, that directory
  can't be moved or removed, and neither can one with a file that is still
  being written.
- **Network**: drivers for Intel's 8254x cards, which QEMU, VirtualBox and
  VMware offer, and for the Realtek RTL8139 (both tried only in QEMU so
  far). On top of them Ethernet, ARP, IPv4, ICMP, UDP, a DHCP client, and
  TCP with retransmission, congestion control and listening ports. Nothing
  is sent, not even to ask for an address, before a program uses the
  network. From then on a task in the kernel handles all packets and
  timeouts; the interrupt handler only wakes it. Answers don't wait for
  programs that compute, and a flood of packets leaves programs their
  turns. Whatever arrives is checked before it is used, and port and
  sequence numbers can't be guessed. In a computer with several cards, the
  first of those that it knows is used.
- **Syscalls**: `int 0x80` — exit, putc, getc, puts, ticks, yield,
  open/close/read/write, getargs for the command-line tail, sbrk, conmode
  for raw console input, one to list a directory, and those for the network
  (20 to 28). User wrappers live in `user/syscall.h` and `user/inet.h`.
  Pointers from user programs are checked against the process's page
  tables before use; a bad one makes the call return -1.
- **Shell**: line editor with history and Tab completion, a parser for
  pipes and redirection, and a table of built-in commands.

## Using the shell

Anything that is not a built-in command runs a program: `wc` is
`/bin/wc.elf`, and a path such as `docs/mine.elf` runs that file. A command
line or a path can have up to 255 characters.

| syntax | meaning |
|---|---|
| `a \| b` | feed the output of `a` to `b` (up to 6 commands; only the first can be a built-in) |
| `a < file` | read input from a file |
| `a > file`, `a >> file` | write the output of the last command to a file, or add it to the end |
| `'a \| b'`, `"a > b"` | quotes at the start of a word keep it as it is, for example a file name with spaces |
| `a &` | run a program in the background (a built-in at the front of a pipeline still finishes first) |

| key | |
|---|---|
| Ctrl-C | stop the running program, or abandon the line being typed |
| Ctrl-\\ | stop a program that uses Ctrl-C for itself |
| Ctrl-D | end of input, for programs that read the console |
| ←/→, Home/End, Delete, Ctrl-U | edit the line |
| ↑/↓ | history |
| Tab | complete the name of a command, file or directory; if there are several, press it again to see them |

Tab adds quotes to a name that needs them. A tab in pasted text counts as a
space. (If the terminal doesn't mark what is pasted, that is any tab with
more input right behind it; one at the very end is still taken for the key.)

| command | description |
|---|---|
| `help` | list commands |
| `about` | about OctoOS |
| `echo <text>` | print text |
| `clear` | clear the screen |
| `ls [-l] [path]` | list a directory; with `-l` also when each file was changed |
| `cat <file>` | print a file |
| `write <file> <text>` | write the rest of the line, with any quotes and `\|` or `>` in it, to a file |
| `rm <path>` | remove a file or empty directory |
| `mv <from> <to>` | rename a file or directory, or move it into the directory `<to>`; a file of that name is replaced |
| `mkdir <dir>` | create a directory |
| `cd <dir>` | change directory |
| `run <file> [args]` | run a program even if a built-in has the same name |
| `ps` | list processes and free frames |
| `kill <pid>` | stop a process |
| `fg [pid]` | bring a background program to the front, where it can read the console |
| `history` | show command history |
| `mem` | print the BIOS E820 memory map |
| `heap` | kernel heap statistics |
| `disk` | ATA drive model and capacity |
| `date` | date and time, from the CMOS clock |
| `uptime` | time since boot (PIT ticks) |
| `peek <hex> [len]` | hex dump of physical memory (the first 256 MiB) |
| `color <fg> <bg>` | set VGA text color |
| `reboot` | reset via the 8042 controller |
| `shutdown` | ACPI-style power off on QEMU/Bochs/VirtualBox |

## Building

Requires `gcc` (with 32-bit codegen, standard on x86-64 Linux), `nasm`,
GNU `make`, `dosfstools` (`mkfs.fat`), and `mtools` (`mcopy`):

```sh
make            # produces os.img
```

## Running

```sh
make run        # QEMU, serial console on stdio (headless)
make run-vga    # QEMU with the VGA window, serial mirrored to stdio
make run-web    # like run, and a browser can look at the files
```

Ctrl-C and the other keys go to OctoOS. To leave QEMU, type `shutdown`, or
press Ctrl-] and then x.

They boot `disk.img`, a copy of `os.img` that keeps the files you save in
OctoOS. Rebuilding updates only the kernel and the programs in `/bin` on it.
Delete it to start afresh. Only one OctoOS at a time can run from it.

The network works without any setup: QEMU gives OctoOS an address, which
takes a second at the first use, and passes its connections on. The other way
round nobody can reach OctoOS, except with `make run-web`: then type `serve`,
and a browser on the same computer shows the files at http://127.0.0.1:8080/
(`make run-web WEB_PORT=9000` takes another port).

On real hardware: write `os.img` to a disk (`dd if=os.img of=/dev/sdX`) and
boot it on a machine with legacy BIOS / CSM boot enabled. It needs a Pentium
or anything after it, a BIOS (not pure UEFI), INT 13h extensions (any
machine from this millennium), and a VGA-compatible text mode or a serial
port. The filesystem and programs are only there if the disk is the primary
master on an IDE controller, or a SATA disk in IDE compatibility mode; from
a USB stick you get the shell and its built-in commands.

## Testing

```sh
make test           # everything
make test T=robust  # only tests whose name contains "robust"
```

The tests (`tests/`, Python 3) boot a test image in headless QEMU, type at
the shell over serial and the PS/2 keyboard, read the VGA screen, and check
the disk afterwards with `fsck.fat` and `mtools`. The test image has extra
programs in `/test` that misbehave on purpose; `os.img` does not. No test
sends anything beyond the computer it runs on: the network of OctoOS ends
at a small one written in Python, which loses, damages and makes up packets,
or at 127.0.0.1.

GitHub runs them for every push (`.github/workflows/test.yml`), once with
QEMU emulating the processor and once with KVM, on a real one. For the
latter: `make test QEMU_ARGS="-accel kvm -cpu host"`.

## User programs

User programs are static ELF executables linked at `0x40000000` (see
`user/user.ld`), started through `user/crt0.c` (which fetches the
command-line tail via the getargs syscall and passes it to
`main(const char *args)`), and talk to the kernel only through
`int 0x80`. `user/lib.h` has a small library: `malloc`, `printf`, strings,
reading lines, and `next_word` to split the arguments, which knows about
quoted words.

Programs can use `float`, `double` and `long double`. They are compiled for
the x87 FPU, not for SSE, so they run on old machines too. `printf` knows
`%f` and `%g` with a width and a precision (`%8.3f`), and `strtod` reads a
number from text; both round correctly, to the last digit. `user/math.h` has
`sqrt`, `pow`, `exp`, logarithms, `sin`, `atan2` and the like. They are never
off by more than one unit in the last place of a double, not even for the
sine of 1e300.

To add a program, write `user/name.c` and add its name to
`USER_PROGS` in the Makefile. The build copies them into `/bin` on the
filesystem image:

| program | |
|---|---|
| `hello.elf` | hello world |
| `ticker.elf` | background multitasking |
| `greet.elf` | interactive console input |
| `cp.elf` | `cp <from> <to>`: copy a file |
| `wc.elf` | `wc [file]`: count lines, words and bytes |
| `grep.elf` | `grep [-i] [-v] [-n] [-c] <text> [file]`: lines that contain a text; put it in quotes if it has spaces |
| `head.elf` | `head [-n N] [file]`: the first lines |
| `sort.elf` | `sort [-r] [-n] [file]`: sort lines |
| `more.elf` | `more [file]`: a screenful at a time (space: page, Enter: line, q: quit) |
| `edit.elf` | `edit <file>`: full-screen text editor |
| `calc.elf` | `calc [expression]`: calculator, such as `calc 2*(3+4.5)^2` |
| `net.elf` | show the network card, the address, the gateway and the name server |
| `ping.elf` | `ping <host> [-n N]`: how long does an answer take? |
| `fetch.elf` | `fetch <url> [file]`: get something from a web server and print or save it |
| `serve.elf` | `serve [port]`: a web server that shows the files on the disk (port 80) |

Where a file is optional, the program reads its input instead: `ls | sort`.

Without an expression, `calc` calculates each line of its input: type
`calc` and then one expression after the other, or let it read a file with
`calc < sums.txt`. An empty line or Ctrl-D ends it, and `help` shows what it
knows: `+ - * / % ^` (`-2^2` is -4), functions such as `sqrt(2)`, `ln` and
`log` (base 10), angles in radians, `pi` and `e`, `ans` for the last result,
names (`x = 3`), and numbers such as `1e-3` and `0x1f`. Results have 15
significant digits, and whole numbers up to 2^53 all of them.

`fetch http://example.com/` prints a page, `fetch http://example.com/ | grep
title` looks for something in it, and `fetch http://example.com/a.txt a.txt`
saves it; if that fails, a file that was there before stays. A file can have
1 MiB at most, and so can a download that is saved. There is no encryption,
so addresses with `https://` don't work, and that includes most sites today.
Only IPv4 is known, and only addresses given out by DHCP.

`serve` can't change any file, but shows all of them to everybody who can
reach the machine. It takes care of five visitors at a time. In QEMU, `ping`
may only get answers from 10.0.2.2, which is the computer that QEMU runs on.

The editor shows its keys on the bottom line: Ctrl-S saves, Ctrl-O saves
under another name, Ctrl-Q quits, Ctrl-F finds (Ctrl-G again), Ctrl-K cuts
lines and Ctrl-U pastes them. Tabs, line endings and bytes it can't display
are kept as they are. It edits files up to 1 MiB.

Ctrl-Z undoes and Ctrl-Y redoes, one action at a time: a run of typed
characters, an Enter, a run of Backspaces, Deletes or Ctrl-Ks, one Ctrl-U,
or a whole text pasted in the terminal. Moving the cursor or saving ends a
run. A new edit takes the place of what was undone. The editor remembers up
to 2000 actions and 1 MiB of erased text; beyond that it forgets the oldest,
and all of them if the text needs the memory.

## Layout

```
boot/boot.asm      boot sector: disk load, E820, A20, GDT, protected mode
kernel/entry.asm   entry stub: stack, .bss zeroing, call kmain
kernel/kmain.c     init order and banner
kernel/gdt.c       GDT with ring-3 segments + TSS
kernel/isr.asm     interrupt stubs (exceptions, IRQs, int 0x80)
kernel/idt.c       IDT, PIC remap, dispatch, user-fault kill
kernel/ctx.asm     context switch + ring-3 entry trampoline
kernel/task.c      task table, spawn/exit/kill/reap, sleep/wakeup, scheduler
kernel/elf.c       ELF32 executable loader
kernel/syscall.c   int 0x80 syscall handlers
kernel/file.c      open files: console, FAT16 files, pipes
kernel/frame.c     physical 4 KiB frame allocator
kernel/paging.c    kernel identity map + per-process address spaces
kernel/fpu.c       floating-point registers: detect, save, restore
kernel/heap.c      kmalloc/kfree over usable E820 memory
kernel/vga.c       VGA text mode driver with ANSI escapes
kernel/serial.c    COM1 UART driver
kernel/console.c   VGA+serial mux, input ring buffer, kprintf
kernel/keyboard.c  PS/2 keyboard (scancode set 1)
kernel/timer.c     PIT at 100 Hz
kernel/rtc.c       date and time from the CMOS clock
kernel/ata.c       ATA PIO driver (primary master, LBA28 read/write)
kernel/fat.c       FAT16: subdirectories, cwd, read/write/delete/move/mkdir
kernel/fatname.c   long and short file names, as they are on the disk
kernel/pci.c       finds devices on the PCI bus
kernel/e1000.c     Intel 8254x network cards
kernel/rtl8139.c   Realtek RTL8139 network card
kernel/net.c       network task, Ethernet, ARP, IPv4, ICMP, UDP
kernel/dhcp.c      gets an address from the network
kernel/tcp.c       TCP connections
kernel/random.c    numbers that can't be guessed
kernel/shell.c     command shell
kernel/string.c    mem*/str* routines
kernel/linker.ld   links the kernel as a flat binary at 0x10000
user/syscall.h     user-mode syscall wrappers
user/crt0.c        user program entry (fetches args, calls main)
user/lib.c         malloc, printf, strings, line reading
user/decimal.c     doubles to decimal text and back
user/math.c        sqrt, pow, sin and other math functions
user/inet.c        starting the network, names to addresses (DNS), messages
user/edit.c        the text editor
user/*.c           the other programs
tests/octo.py      drives a QEMU machine: serial, keys, screen, disk
tests/netpeer.py   the other end of the network cable, for the tests
tests/run.py       test runner
tests/test_*.py    the tests
tests/user/*.c     programs that misbehave on purpose, for the tests
```
