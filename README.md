# OctoOS

A tiny operating system for x86 with a command line and a small
black-and-white desktop, written from scratch in C and NASM assembly: no
GRUB, no libc, no dependencies beyond a compiler. It boots from a raw disk
image, so far only tried in QEMU.

```
  OctoOS 1.0 -- a tiny operating system for x86
  Type 'desktop' for windows and a mouse, 'help' for a list of commands.

octo:/> mkdir docs
octo:/> write docs/note.txt saved to disk for real
ok
octo:/> cat docs/note.txt
saved to disk for real
octo:/> wc docs/note.txt
1 lines, 5 words, 23 bytes
octo:/> ls | wc
6 lines, 14 words, 93 bytes
octo:/> ls > files.txt
octo:/> sleep 60 &
[5] sleep
octo:/> ps
pid  state    name
1    ready    shell *
2    blocked  desktop
5    blocked  sleep
free frames: 16205 (64820 KiB)
octo:/> kill 5
[5] sleep killed
```

`desktop` turns the screen into [windows, menus and icons](#the-desktop) for a
mouse: files with a trash, Notes for writing, Paint for drawing, Sheet for
numbers, BASIC for programs of one's own, Web for simple pages, Share for files
from and to your own computer, the command line in a window, a calculator, a
clock and a puzzle.

To try it on Debian or Ubuntu, in this directory:

```sh
sudo apt install gcc make nasm dosfstools mtools qemu-system-x86
make run-vga
```

Type `desktop` in its window, or `help` for a list of the commands; `shutdown`
ends it. `make run` opens no window: then the command line is in your terminal,
and there is no desktop to be seen. [Running](#running) tells the rest.

Or on any computer that has [Docker](https://docs.docker.com/get-docker/):

```sh
docker compose up
```

Then http://localhost:8080/ is its screen: see [In a browser](#in-a-browser).

## Design

**Boot** (`boot/boot.asm`, 512 bytes): the BIOS loads the boot sector at
`0x7C00`. It reads the kernel from disk to `0x10000` using INT 13h
extensions (LBA), trying again if a read fails, and marks the disk that it
came from, so that the kernel can tell it from all others. It queries the
BIOS E820 memory map into low memory for the kernel to use later, enables
the A20 line via the fast gate, loads a flat GDT, and far-jumps into 32-bit
protected mode at the kernel entry point. Single stage — no second-stage
loader; the kernel lives in the sectors right after the boot sector. The
boot sector doubles as a real MBR: its partition table points at a FAT16
partition starting at LBA 2048.

**Disk layout** (16 MiB image):

```
LBA 0          boot sector + MBR partition table
LBA 1-320      kernel (flat binary, max 160 KiB)
LBA 2047       the mark: the boot sector writes itself here at every boot
LBA 2048-      FAT16 partition (15 MiB) with the filesystem
```

**Kernel** (`kernel/`): freestanding 32-bit C linked at `0x10000` with a
small assembly entry stub that zeroes `.bss`. The kernel runs
identity-mapped in ring 0; user programs run paged in ring 3.

- **Interrupts**: full IDT, the 8259 PICs remapped to vectors 32–47, CPU
  exceptions in the kernel panic with a register dump, and Enter starts the
  computer again. The PIT runs at 100 Hz for timekeeping, and input is fully
  interrupt-driven — the CPU `hlt`s when idle.
- **Console**: output is mirrored to VGA text mode (`0xB8000`) and the COM1
  UART at 115200 8N1, and both understand the common ANSI escapes. Text is
  in UTF-8. The screen has the letters of Western Europe, some Greek ones
  and signs for drawing boxes, and shows a `?` for others, which are right on
  a serial terminal. Input
  from the PS/2 keyboard and serial RX feeds one shared ring buffer, with
  special keys as the escape sequences a terminal sends, so the machine is
  equally usable from a monitor+keyboard or a serial terminal. Programs
  read whole lines, or single keys in raw mode, and can draw on a second
  screen, so that the first one comes back afterwards. While a program reads
  single keys, the screen is its own: what others print is held back, the
  last 4 KiB of it as plain text, and shown afterwards. Only a crash is also
  announced at once, in the last row.
- **Screen as a picture**: one program at a time can have the screen as
  512x342 black and white dots, and with it the PS/2 keyboard and the mouse;
  that is what the desktop is built on. For the monitor it is an ordinary VGA
  mode with 640x480 dots at 60 Hz and a wider black border. The kernel keeps
  a copy of the picture and writes only what changes. It draws the pointer
  itself, 100 times a second, so that moves on while the program computes or
  the disk is busy (but not during a call to the BIOS, which can take 10 ms).
  The program gets keys, clicks and movements from a queue. The text console
  goes on meanwhile and can be seen and typed at by that program. When it
  ends, however it does, the text is back, with all that was printed. If it
  hangs and hasn't asked for a key or click in 5 seconds, Ctrl-\\ ends it.
- **Mouse**: a PS/2 one, or on USB if the BIOS makes that look like PS/2. It
  is only looked for when a program takes the screen, and switched off
  afterwards. In a QEMU window the pointer follows that of your computer
  without being "grabbed". Without a mouse, Ctrl with an arrow key moves the
  pointer, faster if it is held and dot by dot with Shift, and Ctrl with the
  space bar is the button.
- **Waiting input**: up to 4 KiB can wait to be read. When that is nearly
  full, and while the BIOS works, the serial port switches RTS off, so that a
  terminal program with hardware flow control waits. For any other only the
  16 bytes of the UART are left. When a program hasn't read for a second, not
  counting the time that a slow disk took, or for ten seconds in any case,
  what doesn't fit is dropped, to look for a Ctrl-C in it. The shell doesn't
  run a line that lost a part this way. What the program with the screen
  types is never dropped: it is told how much there was room for.
- **Heap**: first-fit `kmalloc`/`kfree` with splitting and coalescing at the
  start of the largest usable E820 region above 1 MiB (at most 8 MiB, or
  two fifths of the region). Processes get the rest, up to 64 MiB.
- **Storage**: only the disk that OctoOS was started from is ever used. If
  it is the primary master ATA drive, that has a driver (polled PIO,
  LBA28 read/write + cache flush). For any other, such as a USB stick, the
  kernel goes back to real mode for a moment and has the BIOS do it (INT
  13h, 32 KiB at a time); meanwhile the BIOS has the timer and its
  interrupts as it left them, and keys wait in the keyboard. Before every
  write, and after an error or a pause, it makes sure that it's still the
  same disk. On top is a FAT16
  driver that parses the MBR partition table and the BPB. Full path and
  subdirectory support with a current working directory, plus write
  operations: create/overwrite files, delete, move and mkdir (both FAT
  copies kept in sync). A file can be as large as the disk has room for. New
  contents are written before the old ones are given up, so a save that
  fails, or is cut off by a power loss, leaves the old file.
- **Check at the start**: before anything else the kernel looks at all that is
  on the disk; with thousands of files that takes a tenth of a second. What a
  power cut has left is put right: a file or folder that was being moved is in
  one place again and not in the trash, the two FATs are the same, and the room
  of what was being written is free. (A file that was being renamed may have
  only its short name, and one that something was being added to can keep some
  room behind its end.) If something else has damaged the disk, it says what, by
  name. If one FAT is damaged, it comes back from the other. A file that is too
  short for its size ends where its own part of the disk ends, and two files
  that share a part get one each, so that they can be copied and deleted without
  harm to others. What has lost its name is in the folder `/Found` then, or
  `/Found 2` if there is one already, under a number. But no file that could be
  read before is gone or different after that, and if more than eight things are
  damaged, each FAT has something that the other hasn't, or something can't be
  read, all stays as it is. In a folder that is damaged itself nothing can be
  deleted or replaced, as its names may lead to what belongs to others.
- **File names**: long ones (VFAT), up to 255 characters, as other systems
  write and read them. Their case is kept but makes no difference, for `Ä`, `Σ`
  or `Ж` as little as for ASCII. (Linux may see two files there. Then each is
  found by its exact name.) Every file also has a short name like
  `LONGNA~1.TXT` and can be found by it. A name can't contain `"*/:<>?\|` or
  end in a dot or a space, and a new one can't have characters that can't be
  typed here (see below). If one from another system has such characters, or
  more than 240 bytes, too many for a command line, it is kept, but the file is
  listed by its short one. In that, bytes outside ASCII are taken for code page
  850, as mtools does, and `:1f` stands for one that can't be shown.
- **Clock**: files get the date and time of the mainboard's clock. With
  `make run` that is your local time; a QEMU started by hand needs
  `-rtc base=localtime` for it. As that clock is set anew at each start, what
  OctoOS keeps is how far it is off: see [Settings](#settings).
- **Sound**: a program in the foreground, or the desktop, can sound the PC
  speaker, one tone at a time. It falls silent when the program ends.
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
  or a network connection. Files are read and written in pieces of 64 KiB,
  and no more of them is in memory. Who reads one gets what it held when he
  opened it, even if it is replaced or deleted meanwhile. Who writes one
  gives it its new contents only by closing it, all at once: until then they
  are on the disk without a name. A program that is stopped or crashes
  doesn't save the files it was still writing, but its redirected output is
  kept. It works in the directory where it was started, even if the shell
  has left that in the meantime. Until it ends, that directory can't be
  moved or removed, and neither can one with a file that is still being
  written.
- **Network**: drivers for Intel's 8254x cards, which QEMU, VirtualBox and
  VMware offer, and for the Realtek RTL8139 (both tried only in QEMU so far).
  On top of them Ethernet, ARP, IPv4, ICMP, UDP, a DHCP client, and TCP with
  retransmission, congestion control and listening ports. Nothing is sent, not
  even to ask for an address, before a program uses the network. From then on
  a task in the kernel handles all packets and timeouts; the interrupt handler
  only wakes it. Programs that compute hold up an answer for no more than one
  turn each (10 ms), and a flood of packets leaves them their turns. Whatever
  arrives is checked before it is used, and port and sequence numbers can't be
  guessed. A program can wait for the network, or go on with other things and
  look now and then how far it is. In a computer with several cards, the first
  of those that it knows is used.
- **Random numbers**, for the keys of encrypted connections, too: from the clock
  of the CPU at each interrupt, from how long the hardware takes to answer, and
  from the CPU's own (`rdrand`) if it has some. In QEMU, `make run` sees to
  that. All of it is mixed with ChaCha20.
- **Syscalls**: `int 0x80` — exit, putc, getc, puts, ticks, yield,
  open/close/read/write, getargs for the command-line tail, sbrk, conmode
  for raw console input, sleep, waitkey (is there input within so many
  ticks?), tone, one to list a directory, those for the network (20 to 28),
  those for the screen as a picture, for removing, renaming and making files
  and directories, and for what there is to know about the machine and to
  set on it (30 to 43), and discard (44), which closes a file without saving
  it. User wrappers live in `user/syscall.h`, `user/inet.h` and
  `user/screen.h`.
  Pointers from user programs are checked against the process's page
  tables before use; a bad one makes the call return -1.
- **Shell**: line editor with history and Tab completion, a parser for
  pipes and redirection, and a table of built-in commands.

## Using the shell

Anything that is not a built-in command runs a program: `wc` is
`/bin/wc.elf`, and a path such as `docs/mine.elf` runs that file. A path can
have up to 255 characters, and a command line 255 bytes: letters outside
ASCII take two or three.

| syntax | meaning |
|---|---|
| `a \| b` | feed the output of `a` to `b` (up to 6 commands; only the first can be a built-in) |
| `a < file` | read input from a file |
| `a > file`, `a >> file` | write the output of the last command to a file, or add it to the end |
| `'a \| b'`, `"a > b"` | quotes at the start of a word keep it as it is, for example a file name with spaces |
| `a &` | run a program in the background (a built-in at the front of a pipeline still finishes first) |
| `# text` | a comment, if the line begins with it |

A file gets what is written to it when the command ends. If that couldn't read
all of its input, or failed before it had written anything, nothing is saved,
and the file stays as it was. In a pipe the next command learns of such an
error, too, and of a crash.

| key | |
|---|---|
| Ctrl-C | stop the running program, or abandon the line being typed |
| Ctrl-\\ or Ctrl-4 | stop a program that uses Ctrl-C for itself |
| Ctrl-D | end of input, for programs that read the console |
| ←/→, Home/End, Delete, Ctrl-U | edit the line |
| ↑/↓ | history |
| Ctrl-L | show the prompt and the line again; the next key does that by itself if a program in the background has printed something |
| Tab | complete the name of a command, file or directory; if there are several, press it again to see them |

Tab adds quotes to a name that needs them. A tab in pasted text counts as a
space. (If the terminal doesn't mark what is pasted, that is any tab with
more input right behind it; one at the very end is still taken for the key.)

Command lines, file names and the editor take the letters of the Latin,
Greek, Cyrillic, Armenian and Georgian scripts and many signs. The shell
refuses a line with other characters: those that need two columns on a
terminal, such as Chinese ones and emoji, accents that are characters of
their own, and Hebrew and Arabic, which run from right to left.

The PS/2 keyboard starts out with the American layout. `keys` lists the
others, and `keys de` changes to the German one, for example, until the
computer is switched off. The [settings](#settings) of the desktop keep it for
good, and so does the line `keyboard de` in the file `/settings`. AltGr and
dead keys work: ´ and then e make é, and with the space bar it is ´ itself.
Ctrl goes by the letter printed on the key. A serial terminal has a layout of
its own.

| command | description |
|---|---|
| `help` | list commands |
| `about` | about OctoOS |
| `echo <text>` | print text |
| `clear` | clear the screen, and bring back its usual colours and the cursor |
| `ls [-l] [path]` | list a directory; with `-l` also when each file was changed |
| `cat <file>` | print a file |
| `write <file> <text>` | write the rest of the line, with any quotes and `\|` or `>` in it, to a file |
| `rm <path>` | remove a file or empty directory |
| `mv <from> <to>` | rename a file or directory, or move it into the directory `<to>`; a file of that name is replaced |
| `mkdir <dir>` | create a directory |
| `cd [dir]` | change directory; without one to `/` |
| `run <file> [args]` | run a program even if a built-in has the same name |
| `do <file>` | run the lines of a text file as commands |
| `ps` | list processes and free frames |
| `kill <pid>` | stop a process |
| `fg [pid]` | bring a background program to the front, where it can read the console |
| `history` | show command history |
| `mem` | print the BIOS E820 memory map |
| `heap` | kernel heap statistics |
| `disk` | the disk's model, or its number if the BIOS is used, and its capacity |
| `date` | date and time |
| `uptime` | time since boot (PIT ticks) |
| `peek <hex> [len]` | hex dump of physical memory (the first 256 MiB), at most 4096 bytes |
| `color <fg> <bg>` | set VGA text color |
| `keys [layout]` | show or change the keyboard layout: `us`, `us-intl`, `uk`, `de`, `ch`, `fr`, `es`, `it` |
| `desktop` | windows and a mouse: starts `/bin/desktop.elf` in the background |
| `reboot` | reset via the 8042 controller |
| `shutdown` | ACPI-style power off on QEMU/Bochs/VirtualBox. If something in the windows isn't saved, or a program in BASIC runs there, this and `reboot` say so, and have to be typed once more |

### Scripts

`do <file>` runs the lines of a text file as if they had been typed, but
without showing them. Empty lines and comments do nothing. Programs that read
the console read the keyboard and not the script, and a `cd` still counts when
the script is over. A script can run others, up to 8 inside each other. There
are no variables, conditions or loops, and `do` itself can't be used with `|`,
`>` or `&`; the lines of the script can. Running a text file by its name only
says how to do it.

A line with a mistake ends the script, and those that it was run from, with
the number of the line: an unknown command, a syntax error, a built-in with
arguments for which it can only show its usage, a program or an input file that
isn't there, an output file that can't be made (unless the disk can only be
read), more than 255 bytes. So does Ctrl-C, or Ctrl-\\ while a program
uses Ctrl-C for itself. A command that was run and failed does not:
`mkdir logs`, for example, may find that there is one, and `keys` may not know
a layout.

If there is a file `/startup`, the shell runs it before the first prompt.
It says so and waits for a second. **Any key then skips it**, such as Enter
(but not one like Shift or F1, which types nothing), and Ctrl-C stops it
later. A key of the PS/2 keyboard can also be held down while the machine
starts.

If the [settings](#settings) say so, the desktop starts after that, also when a
line of `/startup` was wrong, or a second after the start if there is no
`/startup`. The same key skips it, and it doesn't start after Ctrl-C either:
then you have the prompt. A line `desktop` in `/startup` starts it whatever the
settings say.

## The desktop

`desktop` shows windows, menus and icons instead of the text: black and white,
512x342 dots, for a mouse. The computer can also start with it: see
[Settings](#settings). *System → Text Screen* leads back; the shell has gone on
meanwhile, also on the serial port. *Restart* and *Shut Down* are there, too.

A menu opens with a click, and another one chooses; or hold the button from the
title to the item. Items that mean nothing now are grey. In an open menu, the
arrows, Enter and Esc work as well, and Ctrl with the letter beside an item
does the same without the menu. The menus are for the window in front, and some
have one of their own in the place of *View*, such as *Go* in Web.

Clicking on a window brings it to the front. Drag it by its title, and click on
the box at the left of that to close it. Many windows have a box at the bottom
right to change their size, and above it a bar that scrolls; some have another
one below, for sideways. In a dialog, Enter is the button with the thick ring,
and Esc is *Cancel*. Without a mouse, Ctrl with an arrow moves the pointer, and
Ctrl with the space bar clicks.

*Windows* lists all windows in the order in which they were opened, with a tick
at the active one. Choose one to bring it to the front, also from below others.
*Next Window* (Ctrl-E) puts the one in front behind all others, so pressing it
again and again shows one after the other. If there are more windows than fit
on the screen, the list has an arrow at its end, and goes on for as long as the
pointer is on that.

The menu at the left end has the small applications:

- **Calculator**: like one on a desk: every key works at once, so that
  2 + 3 × 4 is 20. The keyboard does it, too. It shows 12 digits, and goes on
  with a few more. *Copy* takes the number, and *Paste* gets one. A comma is
  the point, also in what is pasted.
- **Clock**: with hands, and the date, which *Copy* takes as a text. The time
  is also at the right end of the menu bar. *Settings* can put it right.
- **Puzzle**: put the numbers in order with clicks or arrows. All tiles
  between the one that is clicked and the gap move together.
- **BASIC**, **Notes**, **Paint**, **Share**, **Sheet**, **Terminal** and
  **Web** have their own sections below.

### Files and the trash

A double click on the disk at the top right shows what is on it, and one on a
folder what is in that. Each folder has a window of its own. The line at its
top says how many things are in there, and how much of the disk is used and
free. *View* shows them as icons, or as a list with sizes and dates; folders
come first. A window follows whatever changes in its folder, also from the
shell, and closes if the folder is gone. If there isn't enough memory to look
again, the line at its top says so until there is.

| to | |
|---|---|
| select | click; with Shift for one more or one less; drag a frame over the white; *Select All*; or the arrows, or the first letters of a name |
| open | double click, Enter or *Open*: a folder in a window, a program in the Terminal, a text in Notes, and so a program in BASIC (`.bas`), a picture from Paint (`.bmp`) there, a sheet or a table (`.sheet`, `.csv`) in Sheet, other pictures (`.gif`, `.png`, `.jpg`) and pages (`.html` or `.htm`) in Web. OctoOS can't show other files, not even the PDFs that it makes. Up to 20 at once |
| run | *Run*, or Ctrl-G: a program in BASIC opens and runs at once. Others run in the Terminal, as with *Open* |
| move | drag it onto a folder, a window, the disk or the trash. What it would fall on is inverted |
| rename | click on the name of what is selected already, or *Rename*. Enter or a click elsewhere takes the new name, Esc leaves the old one |
| copy | *Duplicate* puts "text copy.txt" beside "text.txt", and copies a folder with all that is in it |
| throw away | *Move to Trash*, or the Delete key |

*New Folder* makes one in the window at the front, or on the disk if there is
none. *Get Info* tells the kind, the size, the date and the place; for a
folder, the size of all that is in it.

Moving never replaces anything: if there is something of that name already, it
stays where it is, and a dialog says so. If something can't be copied
completely, nothing of the copy is left; but if the power fails while a folder
is copied, a part of it may be there. If it is clear that the disk hasn't
enough room for a copy, a dialog says so before it begins. Before you move or
rename `/bin`, where OctoOS looks for its programs, it asks.

Hundreds of files take their time, and so does a large one: in QEMU, moving
1000 of them took half a minute, and copying one of 100 MB too. What isn't done
after a second shows how far it is, and *Stop* or Esc ends it. The Terminal, the
clock and programs in BASIC go on meanwhile, these a little slower, but the
other windows wait. What has been moved, copied or deleted by then stays so.
Only the copy of a file or a folder that isn't complete yet goes away again.
Something else that the shell or a program has put into the folder meanwhile
stays there, and a dialog says so.

*Move to Trash* and the trash at the bottom right put things into the directory
`/Trash`, where they get another name if there is one like it. Open the trash to
get them out again. *System → Empty Trash* deletes them for good, after a
question, also what is read-only. If the disk is so full that there is no
room for `/Trash`, you can delete something directly instead. Outside of all
folders, nothing else can be called "Trash".

If the power fails while something is moved, it is in one of the two places
after the next start, and a dialog says in which. It also tells if anything else
on the disk was damaged. What there is no room for in the dialog is on the *Text
Screen*.

What a file is goes by the end of its name, such as `.txt`, `.bas`, `.bmp`,
`.sheet`, `.html` or `.elf`, and for all others by its first bytes; the icons
of unknown files above 64 KiB don't tell. While the shell or a program works in
a folder, that can't be moved. Names have the characters that the shell knows,
and Greek or Cyrillic ones are shown as boxes, as the fonts of the windows
don't have them.

### Notes

Notes is for writing. The menu at the left end opens an empty window, and so
does *File → New Note* while a text is in front. A double click on a text, or
*Open*, shows it in one. Lines are broken between words where the window ends,
so another size of the window breaks them elsewhere.

The arrows, Home, End, Page Up and Page Down move, Ctrl-Home and Ctrl-End go to
the beginning and the end of the text, and with Shift all of these select. So
does the mouse: drag, also out of the window for more, click twice for a word,
or click with Shift. *Cut*, *Copy* and *Paste* work from one window to another.
*Undo* goes back word by word and paste by paste, up to 1000 steps, also past a
*Save*.

*Edit → Find* (Ctrl-F) asks for a word, or several, and selects the next place
where they are, from the caret on; behind the last one the first one follows.
*Find Next* (Ctrl-K) goes on with the same word. Small and capital letters are
the same, and so are straight and curly quotes, and blanks and the ends of
lines, any number of them. This works in Web, too, and both share the word.

A dot in front of the name in the title says that something hasn't been saved.
*Save* asks for a name if there is none yet, and *Save As* always does. A name
without an ending gets `.txt`, or the one that the file had before; to have
none, rename the file afterwards. The file goes into the folder that is named
there, or somewhere else if you type a path such as `/letters/ada.txt`. For a
new text it is the one whose window is nearest to the front, but never `bin`,
where the programs are. Closing the window, *Text Screen*, *Restart* and *Shut
Down* ask what to do with changes, and after *Cancel* all windows are still
open; `shutdown` in the shell has to be typed once more then.

When saving fails, because the disk is full for example, the old file is still
there, and the text stays in its window. If the file isn't what it was when it
was opened, Notes asks before it writes over it. If it was deleted meanwhile,
its text counts as not saved, and if it is in the trash, *Save* asks for
another place.

A text can have up to 1 MB. All texts, pictures, sheets and programs that are
open, what *Undo* needs and the clipboard share less than 4 MB, however much
memory the computer has. Tabs, line endings, a missing newline at the end and
bytes that aren't UTF-8 are kept as they are. Characters without a drawing,
such as Greek letters, are shown as boxes and kept as well. A file with NUL
bytes isn't a text.

### Paint

Paint is for drawing, in black and white. The menu at the left end opens an
empty picture of 384x256 dots, and so does *File → New Picture* while one is
in front. A double click on a `.bmp` file, or *Open*, shows that one. Choose a
tool at the left, a width below the tools (they are grey if the tool has none),
and a pattern in the row at the bottom, which shows the current one at its left
end. Then draw with the button held down.

| tool | |
|---|---|
| Select | drag a frame around something, and then drag what is in it to another place. Where it was is white then; with Ctrl or Alt it stays, and a copy is moved (without a mouse, only with Alt). The arrows move it by one dot, Backspace deletes it, and Esc, a click elsewhere or another tool puts it down, but not Hand and Zoom |
| Hand | moves the picture in its window, if there is more of it than can be seen |
| Pencil | thin and black, but white if it begins on something black |
| Brush | round, in the pattern |
| Spray | dots in the pattern, more and more of them while the button is down |
| Eraser | a white square; the widths are those of the eraser then |
| Line | black |
| Fill | click into an area: all of it that has the same colour gets the pattern |
| Text | click, and type, always in black. Words that don't fit go to the next line, Enter begins a new one, and Backspace takes letters back. There is room for about 4000 letters at one place, but none below the picture. In the place of the widths there are two fonts, and the text changes with them until it is finished by a click elsewhere, another tool or a command |
| Zoom | click on a place to see it 8 times as large. All tools work there as well, on what is shown, and below the widths is the same place in its real size. Click on the tool to go back |
| Rectangle, Oval | an outline, or beside it one that is filled with the pattern |

With Shift, lines go straight or at 45 degrees, rectangles become squares and
ovals circles, and Pencil, Brush and Eraser stay in one row or column.

*Undo* takes back one stroke after another, also past a *Save*. All that is
typed at one place is one step, and so is all that is done with something
selected until it is put down. What it changes is always shown: if need be, the
picture moves in its window. The steps of a picture have 256 KB together: that
is room for hundreds of strokes, but only for some twenty that change all of
it. A very large picture keeps the last four of those at least. All pictures and
texts that are open share their memory, see [Notes](#notes).

*Cut* and *Copy* take what is selected. *Paste* puts it into the middle of the
window, selected, also in another picture. The clipboard has what was copied
last, a text or a picture, and *Paste* is grey where that can't go. While you
type, Text takes a text from there. A picture in [Web](#web) can be copied, too.

*Save*, the questions and the dot in the title are the same as in Notes, also
when others change or delete the file. A name without an ending gets `.bmp`, by
which other computers know what it is. A file from elsewhere can have 1, 4, 8,
24 or 32 bits for each dot, and up to 1024x1024 of them, but it can't be
compressed. If there are colours or greys in it, they become black dots, more of
them where it is darker. That is a new picture without a name, so the file stays
as it is. Paint can't change the size of a picture, and other kinds of files,
such as `.png` and `.jpg`, can't be read; [Web](#web) shows them.

### Sheet

Sheet is for numbers in cells: the costs of a household, a table of results, a
list. The menu at the left end opens an empty one, and so does *File → New
Sheet* while one is in front. `/examples/budget.sheet` shows what it can do.

Choose a cell and type. Enter takes what you have typed and goes down, Tab goes
to the right, and after a row with Tabs, Enter goes to the beginning of the
next one. With Shift they go the other way. An arrow takes it, too, and goes
there; Esc leaves what was there before. To change something, click into the
line above, or twice on the cell, or press Enter on it. Then the arrows move in
the line.

| typed | |
|---|---|
| `12`, `-3.5`, `3,5`, `1e3`, `12%` | a number. A comma is the point, as in the Calculator, but `1,250` and `1,250,000` are more than a thousand |
| `=B2*C2` | a formula |
| `'12` | a text, whatever follows the `'` |
| `Rent`, `007`, `1/2` | all else is a text, also what begins with 0 as a telephone number does |

Drag to select several cells; or use the arrows with Shift, or click with
Shift. A click on a letter or a number selects a whole column or row, and one
on the corner, or *Select All*, everything that is used. The line above says
the sum and the average of what is selected. Backspace or Delete empties it.
Home and End go to the first and the last cell of the row, and with Ctrl of the
sheet. There are 256 columns (A to IV) and 9999 rows, as far as the memory
goes.

#### Formulas

A formula begins with `=` and has numbers, cells (`B2`), ranges (`B2:B9`, only
for functions), texts in quotes, `+ - * / ^ %`, `&` to join texts, comparisons
(`=`, `<>`, `<`, `<=`, `>`, `>=`) and brackets. What is calculated first is as
in other spreadsheets, also where that is odd: `-2^2` is 4, and `2^3^2` is 64.
While you type one, click on a cell or drag over several to put in its name, or
go there with the arrows, for a range with Shift. Brackets that are still open
at the end close themselves.

| | |
|---|---|
| `SUM AVERAGE MIN MAX COUNT PRODUCT` | of any cells, ranges and values, such as `SUM(B2:B9,C4)`. In cells, only numbers count |
| `ROUND(x,2)` `INT` `ABS` `SQRT` `MOD(x,y)` | `INT` rounds down, `MOD` is the remainder |
| `PI()` `EXP` `LN` `LOG10` `SIN` `COS` `TAN` | angles are in radians |
| `IF(B2>10,"much","little")` `AND` `OR` `NOT` | with `TRUE` and `FALSE` |

`;` between the values is fine as well, and then a comma in a number is its
point. An empty cell is 0. When a formula moves, by *Fill*, *Copy* or *Sort*,
the cells in it move along, but not what has a `$`: `$B$4` stays, and `B$4`
only moves sideways. When you insert or delete rows and columns, or cut cells
and paste them elsewhere, formulas follow.

What goes wrong is shown in the cell, and passed on to all that use it:
`#DIV/0!`, `#VALUE!` (no number), `#REF!` (a cell that is gone), `#NAME?` (from
a file: nobody knows this name), `#NUM!` (no result, or too large) and `#LOOP!`
(a cell that needs itself). Choose the cell, and the line above says what it
is, or where the mistake comes from.

#### The menu Cells

*Insert* and *Delete* take as many rows or columns as are selected. *Fill Down*
(Ctrl-D) copies the first row of what is selected into the others, *Fill Right*
(Ctrl-R) the first column; if it is only one, they copy the one before it.

*Sort* orders rows by the column of the current cell: numbers first, then
texts, empty ones last, and equal ones stay as they were. With one cell
selected, that is all around it up to an empty row. A heading stays at the top:
a first row in bold, or one without numbers above numbers; and a last row in
bold stays at the end. If you select rows in one column, all that is in them
moves along; in several columns, only what is selected.

*As Typed*, *1234*, *1234.50* and *12%* are how numbers look; the cell keeps
all digits. Where they look like *12%*, a 5 that you type is 5%. *Bold*
(Ctrl-B) is for texts, too. A whole column or row has a look also for what is
typed there later. Drag the line between two letters to change how wide a
column is, and click on it twice to make it fit. A number that doesn't fit loses
digits behind the point, and if that isn't enough, the cell is full of `#`.

*Undo* goes back step by step, as far as 256 KB and the memory go. What you
*Cut* stays where it is, with dashes around it, until you *Paste* it: then it
moves there, and formulas that use it follow. If you press Esc or change
anything else before, it is only copied. *Copy* also puts the cells on the
clipboard as a text with tabs, for Notes, and lines with tabs from Notes or a
page become cells. *Find* looks at formulas and at what the cells show. A large
sheet is calculated bit by bit while everything else goes on; until that is
done, the line above says so.

#### Its files

*Save*, the questions and the dot in the title are the same as in Notes. A name
without an ending gets `.sheet`. That is a text, which a person or a program
can write as well: a line with the version, and then one for each column, row
or cell that isn't empty or as usual. The columns and rows come first, and a
cell looks like these unless it has words of its own:

```
OctoOS sheet 1
A width 120
B 1234.50
1 bold
A1: Rent
B2: 850
B3 plain: 12
B14 1234.50 bold: =SUM(B2:B13)
```

Before the colon there can be `width` (of a column, in dots), `1234`,
`1234.50`, `12%`, `bold` and `plain`; behind it is what somebody would type. A
later OctoOS will read these files, and if it has to write others, the number
in the first line will be a higher one, which this OctoOS refuses.

Sheet also opens tables from other programs, `.csv`, with commas, semicolons or
tabs between the cells, in UTF-8 or windows-1252. Where semicolons separate, a
comma is usually the point. It is the same in all of a file, and what has the
other one stays a text, such as `24.12` for a day beside `3,50`. *Save* and
*Save As* write such a table if the name ends with `.csv`, in UTF-8 and with the
separators and the point that it had: only what the cells show, but with all
digits. If formulas or looks get lost, or line ends in the middle of a text,
which are blanks here, it asks first. If a file is too large or has lines that
make no sense, the rest opens without a name, so that nobody saves it over the
whole one.

A program in BASIC reads and writes tables with `INPUT #` and `WRITE #`:

```
OPEN "prices.csv" FOR OUTPUT AS #1
FOR i = 1 TO 10: WRITE #1, "thing " + STR$(i), i * 1.5: NEXT i
CLOSE #1
```

### BASIC

BASIC is a language for programs of one's own, in the style of the 1980s: old
listings with line numbers and `GOTO` mostly run, and tidy ones do without
these. *BASIC* in the menu at the left end opens an empty window. Type this:

```
' Balls
FOR i = 1 TO 60
  x = RND(384): y = RND(256): r = RND(30)
  COLOR RND(15)
  FILLCIRCLE x, y, r
  COLOR 1
  CIRCLE x, y, r
  PAUSE 0.05
NEXT i
PRINT "That was all."
```

and choose *File → Run*, or press Ctrl-G. The program gets a window of its own,
and draws. This is how it works:

- All that stands between `FOR` and `NEXT` is done 60 times. The first time `i`
  is 1, then it is 2, and so on.
- `i`, `x`, `y` and `r` are *variables*: names for numbers. `x = 5` lets `x`
  be 5 from then on, until it gets another value.
- `RND(384)` is a number from 1 to 384 that nobody knows before. The picture is
  384 dots wide and 256 high, and `x` and `y` count them from its upper left
  corner, to the right and down.
- `FILLCIRCLE x, y, r` draws a filled circle around that dot, `r` dots to each
  side, and `CIRCLE` only its edge. `COLOR` says how: 1 is black, and the
  numbers up to 15 are patterns. `PAUSE` waits for so many seconds.
- What is behind a `'` is a comment. It does nothing.

Now change the 60 or the 30, and press Ctrl-G again. You can't break anything:
if something is wrong, you are told what, and in which line. *File → New
Program* opens a window for the next one:

```
' Guess a number
secret = RND(100)
DO
  INPUT "Your guess? "; g
  n = n + 1
  IF g < secret THEN PRINT "More!"
  IF g > secret THEN PRINT "Less!"
LOOP UNTIL g = secret
PRINT "That took you "; n; " guesses."
```

`INPUT` asks, and waits until you have typed a number in the program's window.
It is `g` then. `IF` does what is behind `THEN` only if that is so, and all
between `DO` and `LOOP` is done again and again until `g` is the secret number.

The folder `/examples` has seven more, to be read, changed and run:

| | |
|---|---|
| `guess.bas` | find out a number: `PRINT` and `INPUT` |
| `curves.bas` | what a pen in a rolling wheel draws |
| `mirror.bas` | draw with the mouse, and see it eight times |
| `tune.bas` | plays music and writes down the notes |
| `bricks.bas` | a game with a ball, for the mouse. It keeps the best result |
| `shopping.bas` | a list that is still there the next time |
| `life.bas` | a world of cells that live, die and are born |

This text is on the disk, too: it is `README.md`, and Notes can show it beside
your program.

**Writing.** A program is a text whose name ends in `.bas`, and all of
[Notes](#notes) is there for it: *Save* adds that ending, and what is saved with
another one is no program any more. All letters have the same width, 64 fit into
a line, and a new line begins with as many spaces as the one before.

**Running.** *Run* takes the text as it is in the window, saved or not. If
something in it is wrong, a dialog says what, and the line is selected. What
goes wrong only while it runs is written into its picture, white on black, and
the line is selected in the text as well, unless that has been changed since,
and not while you are writing there. A program goes on while you do something
else, and several can run at once, even if one never comes to an end. In its own
window, the menu has *Stop* in the place of *Run*. When it is over, the title
says "ended", and *Run* begins again with the newest text. Closing the window
stops the program without a question, and so do *Text Screen*, *Restart* and
*Shut Down*. In the window of a folder, *Run* opens the program that is selected
and runs it at once.

**Its window** is a picture of 384x256 dots at first. `PRINT` writes into it, 25
lines of 63 letters, black on white; below the last line, all of the picture
moves up. What has been drawn is seen at the next `PAUSE` or `INPUT`, or after a
tenth of a second. So a game can draw everything again and again without
flicker, with a `PAUSE 0.02` after each picture. Keys go to the program while
its window is the active one, Esc as well, but not those of the menus. A key
that is held down comes again only after a moment, as in a text, so a game is
smoother with the mouse. An `INPUT` takes up to 250 letters, or as many as fit
into a small window. The speaker belongs to all: the last tone is heard. *Copy*
puts the picture on the clipboard, for Paint. Letters that the
[Terminal](#the-terminal-window) doesn't have, such as `€` and `ő`, are little
squares in programs and for `PRINT`, but `TEXT` knows them.

**The language.** Capital and small letters are the same, except in texts.
Spaces separate words: `FOR i`, not `FORi`. `:` stands between statements in one
line. A comment begins with `REM` or `'`. A line can begin with a number, or
with a label such as `again:`, which `GOTO` and others can name.

Names have letters from a to z, digits and `_`, up to 40. A name that ends in
`$` is that of a text, all others are numbers: `name$ = "Ada"`, `points = 7`. A
variable is 0 or empty until it gets a value, and belongs to the whole program.
Words such as `PI` or `width` can be names, too: if a program gives a value to
one, that is what it means there. A number has about 15 digits, of which `PRINT`
shows 9, or all of a whole number.

| statement | |
|---|---|
| `a = 1`, `LET a$ = "x"` | give a value to a variable. A `"` in a text is written twice |
| `DIM a(10)`, `DIM b$(3, 4)` | make an array of numbers or texts, for the indexes from 0 to that, one to three of them. A second `DIM` empties it |
| `SWAP a, b` | exchange two values |
| `PRINT a; b$, c` | show values, also as `?`. Between them, `;` leaves no space, and `,` goes to the next column of 16, or to the next line if there is none left in this one. At the end, both stay in the line. `TAB(n)` goes on in column n |
| `INPUT a`, `INPUT "Your name? "; n$, x` | ask for one or more values, with commas between them. If the question doesn't end with a space, a `?` follows, but not with a `,` behind it. Spaces in front of an answer don't count |
| `IF a = 1 THEN PRINT "one" ELSE PRINT "more"` | in one line, and it is over with that. `THEN 100` goes to the line with that number |
| `IF a = 1 THEN` … `ELSEIF a = 2 THEN` … `ELSE` … `END IF` | in several lines: nothing is behind `THEN`. `ENDIF` is the same as `END IF` |
| `FOR i = 1 TO 10 STEP 2` … `NEXT i` | count. Without `STEP` by 1. The name behind `NEXT` may be missing |
| `WHILE a < 5` … `WEND` | as long as that is so |
| `DO` … `LOOP` | again and again. One of the two can have `WHILE` or `UNTIL` and a condition behind it |
| `EXIT FOR`, `WHILE`, `DO`, `SUB` or `FUNCTION` | leave the innermost one |
| `GOTO 100`, `GOTO again` | go on somewhere else. `GO TO` is the same |
| `GOSUB 100` … `RETURN` | the same, and come back |
| `ON n GOTO 100, 200`, `ON n GOSUB a, b` | to the first of them if n is 1, and so on |
| `SUB draw(a, b$)` … `END SUB` | a statement of one's own, used as `draw 1, "x"` or `CALL draw(1, "x")` |
| `FUNCTION twice(a)` … `RETURN a * 2` … `END FUNCTION` | a function of one's own, used as `twice(5)`. If it gives a text, its name ends in `$` |
| `LOCAL i, t$` | variables that belong only to this `SUB` or `FUNCTION`, as its parameters do |
| `DATA 1, two, "a, b"` … `READ a, b$, c$` | values in the program, read one after another |
| `RESTORE`, `RESTORE more` | read them again from the first one, or from that label |
| `RANDOMIZE 5` | `RND` gives the same numbers in every run. Without a number, or without `RANDOMIZE`, they are always others |
| `PAUSE 0.5` | wait so many seconds |
| `CLS`, `LOCATE row, column` | clear the screen; go to a place, from 1, 1 on |
| `SOUND 440, 0.5`, `BEEP` | a tone of 440 Hz, and the program waits until it is over after half a second. Without the time, both go on, the tone until `SOUND 0` |
| `PLAY "T120 O4 L4 C D# E- A2 P4 > C. < B"` | a tune: notes with `#` or `-`, and a length: 2 is a half note, and a dot makes it longer. `L` is the length for notes without one, `T` the tempo, `O` the octave from 1 to 8, `<` and `>` go down and up, `P` or `R` is a rest |
| `END`, `STOP` | end the program |

From the strongest to the weakest, the operators are `^`, the sign `-`, `*` and
`/`, `\` (a division without the part behind the point), `MOD` (what is left by
it), `+` and `-`, then `=` `<>` `<` `>` `<=` `>=`, which give `TRUE`, that is
-1, or `FALSE`, that is 0, then `NOT`, `AND`, `OR` and `XOR`: `a > 1 AND a < 5`.
Of other whole numbers, these four work on the bits. `+` also joins texts, but
not a text and a number: that needs `STR$`, as in `"Points: " + STR$(points)`.
Behind `IF` and the like, everything but 0 is true: `IF MOUSEB THEN` asks for
the button, and not `IF MOUSEB = TRUE`, as that is 1.

| function | |
|---|---|
| `ABS(x)`, `SGN(x)` | without its sign; only that, as -1, 0 or 1 |
| `INT(x)`, `FIX(x)`, `ROUND(x, 2)` | a whole number: the next lower one, the next one towards 0; the nearest with two digits behind the point, or none if the 2 is missing |
| `MIN(a, b)`, `MAX(a, b)` | the smallest and the largest one, also of more than two |
| `SQR(x)`, `EXP(x)`, `LOG(x)` | square root, e to the power of x, logarithm to the base e |
| `SIN(x)`, `COS(x)`, `TAN(x)`, `ATN(x)`, `ATN2(y, x)`, `PI` | angles are in radians. `ATN2` gives that of the point (x, y) |
| `RND`, `RND(6)` | a random number from 0 up to 1; a whole one from 1 to 6. `RND(1)` is the same as `RND`, for old listings, but `RND(n)` is 1 if n is |
| `TIMER`, `TIME$`, `DATE$` | seconds since the start of the computer; `14:05:09`; `2026-12-30` |
| `LEN(a$)` | how many letters |
| `LEFT$(a$, 2)`, `RIGHT$(a$, 2)`, `MID$(a$, 3, 2)` | the first two, the last two, and two from the third one on; without the last 2, all from there on |
| `INSTR(a$, b$)`, `INSTR(5, a$, b$)` | where in a$ is b$, beginning to look at the first or the fifth letter? 0 if it isn't there |
| `UPPER$(a$)`, `LOWER$(a$)` | in capital or small letters |
| `STRING$(5, "ab")`, `SPACE$(5)` | the same text or a space, five times |
| `STR$(x)`, `VAL(a$)` | a number as a text, and the other way round |
| `CHR$(65)`, `ASC(a$)` | the letter with this number, here an A; the number of the first letter. They are those of Unicode |
| `INKEY$` | the key that was pressed, or an empty text. It doesn't wait. Keys without a letter are `UP`, `DOWN`, `LEFT`, `RIGHT`, `ENTER`, `ESC`, `TAB`, `BACKSPACE`, `DELETE`, `HOME`, `END`, `PAGEUP` and `PAGEDOWN` |

These need a picture, and so they work only in a window. The dot (0, 0) is at
the top left, places are rounded to the nearest dot, and what lies outside of
the picture isn't seen:

| | |
|---|---|
| `WINDOW 480, 300` | an empty picture of another size, from 64 x 64 to that. It has 384 x 256 dots without it |
| `WIDTH`, `HEIGHT` | its size |
| `COLOR n` | how all is drawn from now on: 0 is white, 1 black, and 2 to 15 are the patterns of Paint. The letters of `TEXT` and the dots of a `PICTURE` are white or black |
| `PEN n` | how wide lines are, from 1 to 16 dots |
| `PLOT x, y`, `LINE x1, y1, x2, y2` | a dot, a line |
| `BOX x, y, w, h`, `FILLBOX x, y, w, h` | a rectangle; `w` dots wide and `h` high |
| `CIRCLE x, y, r`, `FILLCIRCLE x, y, r` | a circle around that dot |
| `OVAL x, y, w, h`, `FILLOVAL x, y, w, h` | what fits into that rectangle |
| `PAINT x, y` | fill all around that dot that has its colour |
| `TEXT x, y, a$`, `TEXT x, y, a$, 1` | letters at any place, in a small or a large font |
| `PICTURE "tree.bmp", x, y` | a picture that was drawn in Paint, with its upper left corner there. It comes from the folder of the program (`/` if it isn't saved yet), or has a whole path. It is read once, and is quick after that. Only what is black in it is drawn, and what is there already stays in its white parts, until a `CLS`: see below |
| `POINT(x, y)` | 1 if that dot is black, 0 if not |
| `MOUSEX`, `MOUSEY`, `MOUSEB` | where the mouse is in the picture, or at its edge if it is outside, and 1 if its button is down in there or was pressed since the last time. So an earlier click counts as well: `DO: PAUSE 0.02: LOOP WHILE MOUSEB` lets go of it before the program waits for a new one |

For a game, draw each figure in a picture of its own, in its upper left corner.
This one follows the mouse in front of a wall:

```
DO
  CLS
  PICTURE "wall.bmp", 0, 0
  PICTURE "man.bmp", MOUSEX, MOUSEY
  PAUSE 0.02
LOOP
```

After `COLOR 0`, a picture that is drawn once more where it was goes away again.
And if the wall shouldn't be seen through the man, draw his shape, all in black,
as another picture, and show that one in white first.

**Saving something.** What a program should remember when it runs again, such as
the best result of a game, goes into a file. This one counts how often it has
been started:

```
' How often?
IF EXISTS("count.txt") THEN
  OPEN "count.txt" FOR INPUT AS #1
  INPUT #1, n
  CLOSE #1
END IF
n = n + 1
PRINT "This program has run "; n; " times."
OPEN "count.txt" FOR OUTPUT AS #1
PRINT #1, n
CLOSE #1
```

The first time there is no such file, and `n` is 0. A file that is open has a
number, here 1, by which the others know it. `count.txt` is a text as any other:
it is in the folder of the program, and Notes can show and change it.

If there is more to remember than one number, such as a name and a result, the
first of these lines writes it into a file `FOR OUTPUT`, and the second reads it
again from one `FOR INPUT`:

```
WRITE #1, name$, best
INPUT #1, name$, best
```

| | |
|---|---|
| `EXISTS("a.txt")` | `TRUE` if there is such a file |
| `OPEN "a.txt" FOR INPUT AS #1` | to read it from its beginning. The number is one from 1 to 8 |
| `OPEN "a.txt" FOR OUTPUT AS #1` | to write a new file. If there is one of that name, the new one takes its place |
| `OPEN "a.txt" FOR APPEND AS #1` | to write more at its end, or a new one if there is none |
| `CLOSE #1`, `CLOSE` | what was written is saved now, and the number is free again. Without a number, that is so for all that are open |
| `PRINT #1, "Points: "; a` | as `PRINT`, but into the file: lines for people, or for `LINE INPUT #`. `INPUT #` can read a number that stands alone in its line; everything else is written for it with `WRITE #` |
| `WRITE #1, a, b$` | values for `INPUT #`, which gets back exactly the same: there are commas between them, texts are in quotes, and numbers have all their digits |
| `INPUT #1, a, b$` | the next values. Each ends with its line or at a comma, a number also at a space, and a text in quotes only behind them. Nothing between two commas is 0 or an empty text. An empty line is an empty text, too, but is passed over on the way to a number |
| `LINE INPUT #1, a$` | the next line, with all that is in it. `LINE INPUT "Text? "; a$` does the same for what somebody types |
| `EOF(1)` | `TRUE` if there is no more to read: `DO UNTIL EOF(1)` … `LOOP`. Even an empty line at the end is more, and gives 0 as a number |
| `KILL "a.txt"` | delete it |

A name is that of a file in the folder of the program (`/` if it isn't saved
yet), or a whole path, such as `/notes/a.txt`. What is written is only in memory
until `CLOSE`, or until the program comes to its end, which saves all that is
still open. *Stop*, closing the window and the end by a mistake don't: they
leave the old file as it was. A file that is open is in memory as a whole, so it
can't have more than about 500 KB in a window. And no program in BASIC can
change what is in `/bin`, where the programs of OctoOS are, or `/startup`, which
could do that at the next start. All other files are open to it.

**When something goes wrong.** A mistake is told with its line, counted from the
top of the text as an editor does it: `Line 12: there is no FOR for this NEXT.`
In an old program the line's own number follows in brackets. Many are found
before the program begins. One that shows only while it runs is its end, unless
it handles that itself. This program shows a file, and if there is no such file,
it asks again:

```
' Show a file
ON ERROR GOTO oops
again:
INPUT "Which file? "; name$
OPEN name$ FOR INPUT AS #1
DO UNTIL EOF(1)
  LINE INPUT #1, a$
  PRINT a$
LOOP
CLOSE #1
END

oops:
PRINT "Sorry, "; ERROR$
CLOSE #1
RESUME again
```

After `ON ERROR GOTO oops`, a mistake doesn't end the program, but leads to that
label, to its *handler*. There, `ERROR$` is the sentence that you would have
seen, and `RESUME again` says that the mistake is dealt with, and where it goes
on. A file stays open after a mistake with it, so the handler closes it; if none
is open, that does no harm. The `END` keeps the program out of the handler if
all goes well.

Often there is a shorter way: just go on, and look whether something was wrong.
`ERR` is the number of the last mistake, or 0 if there was none:

```
ON ERROR RESUME NEXT
OPEN "best.txt" FOR OUTPUT AS #1
IF ERR = 0 THEN PRINT #1, best: CLOSE #1
IF ERR THEN PRINT "Sorry, "; ERROR$
```

| | |
|---|---|
| `ON ERROR GOTO oops` | after a mistake, go on at this label, or at the line with that number |
| `ON ERROR RESUME NEXT` | after a mistake, go on with the next statement. `ERR` is 0 from here on until there is one |
| `ON ERROR GOTO 0` | a mistake ends the program again. In a handler, so does the one that has led there |
| `RESUME`, `RESUME NEXT`, `RESUME again` | the end of a handler: try the same statement once more; go on with the next one; go on at that label. Another mistake before that ends the program |
| `ERR`, `ERL`, `ERROR$` | the last mistake: its number, its line (its own number, if it has one) and what was wrong. This stays, even if all goes well after it, until `ERR = 0` or another `ON ERROR RESUME NEXT` |
| `ERROR 200` | make a mistake with this number, from 1 to 255. In a handler, `ERROR ERR` is the same as `ON ERROR GOTO 0` |

If the mistake is in the first line of a loop or an `IF`, the next statement is
the one behind all of it. A statement that has gone wrong gives no variable a
new value, except for those that it had read already, and leaves nothing in a
file. `RESUME` reads these again, but if a value in `DATA` or in a file was
wrong itself, it goes on with the one behind that.

In a `SUB` or `FUNCTION`, `ON ERROR` holds until its end. Without one there,
that of the caller does, and `RESUME` goes back into the `SUB`. If it has called
itself, a handler in it sees the variables of the last call. `RESUME again` ends
all calls that came from there, but a `GOSUB` still waits for its `RETURN`.

If `CLOSE` can't save a file, because the disk is full, it stays open, and
nothing is lost: `RESUME` or another `CLOSE` tries again, and so does the end of
the program. `KILL` makes room, and can also delete the old file of that name.
Only the next `OPEN` with the same number or name gives up on it. If a file
can't be saved at the end, and the program doesn't know of it yet, you are told
even after `ON ERROR RESUME NEXT`: there is no next statement.

The numbers are those of old BASICs, as far as they had one:

| | | | |
|---|---|---|---|
| 3 | `RETURN` without a `GOSUB` | 28 | too many calls inside of each other |
| 4 | no more `DATA` | 52 | no open file has this number |
| 5 | a value that isn't possible there | 53 | no such file |
| 6 | a number is too big | 54 | the file is open for something else |
| 7 | not enough memory | 55 | the file is open already |
| 9 | outside of the array | 61 | the disk is full |
| 11 | a division by 0 | 62 | no more to read |
| 13 | a text where a number is needed | 64 | no file can have this name |
| 15 | a text is too long | 70, 71 | this can't be changed; the disk can't be read or written |
| 20 | `RESUME` without a mistake | 76 | no such folder |

A text can have up to 32767 bytes (a letter such as `é` takes two), calls of
`SUB` and `FUNCTION` can go 10000 deep, and otherwise only the memory counts. In
a window, a program can use 1 MB: an array of 100,000 numbers fits. `GET #` and
`PUT #` for a place in the middle of a file, `PEEK` and `POKE`, `DEF FN` and
variables such as `n%` are not there, on purpose. Where a whole number is
needed, as for an index, it is rounded down.

**On the command line**, `basic /examples/guess.bas` runs a program with text
only. The names of files lead there from the current directory. What is printed
can go into a file or a pipe, and `INPUT` and `INKEY$` can read from one.
`INKEY$` gets keys only if what is printed is seen on the screen. Ctrl-C ends a
program. `INPUT` at the end of what there is to read, or after Ctrl-D, is a
mistake, which a program can handle once: the second one ends it. BASIC needs a
computer with a floating-point unit.

### The terminal window

This is the text screen in a window. The shell, the editor, the games and all
other programs work there as they do without the desktop, and the serial port
types and reads on the same screen. Closing the window stops nothing: opened
again, it shows what has happened since.

The text is black on white, also after `color`. What has another ground than
most of the screen is white on black, and bright letters are bold. Otherwise
colours make no difference.

Every key goes to the program in the window, with Ctrl as well: Ctrl-C stops
it, and Ctrl-W doesn't close the window, nor does Ctrl-E go on to the next one.
So the menus show no keys while this is the active window, but they work with
the mouse.

Drag over the text to select it, line by line, or click twice on a word or a
path. *Copy* takes that without the spaces at the ends of the lines. A line
that goes on in the next row stays one line. Other text that appears in its
place ends the selection. *Paste* types what has been copied: for the editor it
is one step to undo, but the shell runs each line that is complete. A long text
waits until the program takes it in. Ctrl-C drops what is left of it by then,
and so does closing the window.

A program that is opened in another window is run here, by typing its name. (The
games are `snake.elf` and `blocks.elf` in the folder `bin`.) If something else
is still running, or somebody has begun a line, a dialog says so instead.

*Restart* and *Shut Down* ask first if a program is running here, as they can't
know what it hasn't saved. And `shutdown` typed here has to be typed once more if
a text or picture in another window isn't saved.

### Web

Web shows simple pages: text with headings, links, pictures, lists, tables and
small forms. They come from the network or from the disk. The menu at the left
end opens the first one, `/web/start.html`, which has a few sites to begin
with. A double click on a `.html` or `.htm` file opens that; if it is in a
window already, it is read again. *File → New Web Window* gives another window,
and each loads its own pages.

It isn't a browser for today's web. It gets pages from most sites, with
[`https`](#who-is-this-site), too, but many of them are made for others. These
things are missing:

- Scripts, styles, sounds, and all that moves. A site that is made by scripts
  has nothing to show here, and its page says so.
- The newest kinds of pictures (WebP, AVIF, SVG). There is the text that
  describes one, in a frame.
- Forms that send something with POST or have a password, and cookies. So
  nobody can sign in anywhere.
- Compressed pages. OctoOS says to each server that it can't read them, but
  some send them all the same.

What works is small and old sites, those that are mostly text or care for simple
browsers, and whatever you serve yourself.

The buttons at the top lead back, forward and to the first page, and the last
one loads this page once more, or stops one that is coming. What has nothing to
do has only half of its dots. Beside them is the address: click on it, type
another one, and press Enter. `example.com` is short for `http://example.com/`,
since that finds the old sites as well, and the others send it on to `https` by
themselves. Where nobody answers, the page about it has the address with `https`
as a link, or the one with `http` if there was only nobody for `https`. What
begins with a slash, such as `/web/page.html`, is a file on the disk. While the
mouse is over a link, the address of that is there. A page is shown when all of
it has come. Until then, the old one can still be used, and the header says how
much of the next one there is; if that is stopped, the old one stays. If a page
can't be loaded, another one says why, and the address stays for a correction.
If the connection breaks before its end, the page is shown, and its last line
says so. Some old servers never tell where the end is: then that line says that
there may be more.

| | |
|---|---|
| scroll | the arrows, Page Up and Page Down, the space bar (with Shift: up), Home, End |
| go back | the first button, or Backspace. That leads to the same place in the page, for up to 30 pages. They are loaded again for that |
| go to the next field | Tab: from field to field in the page, then to the address, then back to the page. Enter in a field sends the form |
| choose from a list | with Tab it becomes black. The space bar or an arrow opens it; then arrows, Page Up and Down, Home, End, or the first letter lead to a line, and Enter chooses it |
| stop | the last button, or Esc |
| copy | drag over the text, or click twice on a word, or *Select All*; then *Copy*. A picture with nothing else beside it is copied as it is shown, for Paint |
| see a picture alone | click twice on it. That leads to its own address, where *File → Save As* saves its file. The way back is the same as ever |
| find a word | *Edit → Find*, or Ctrl-F, and Ctrl-K for the next place. It begins behind what is selected, or else at the top of the window. The words can go on across links, bold letters and the ends of lines. What is in fields, buttons and lists doesn't count |
| keep a page | *File → Keep This Page*, or Ctrl-S, adds a link to the list in `/web/start.html`. For a page that is there already, *Take It Off* takes out the line that Web has written; others you can take out with *Edit*. The menu *Go* has all links in this list |
| see where you have been | *Go → History*: see below |
| save a page | *File → Save As*. One from the network gets a first line with its address, so that its links go on leading to where they did. For paper, or for another computer, there is [Save as PDF](#save-as-pdf) |

The start page is an ordinary page: *Edit* there to give the links other names
or another order, or to write some yourself. The menu *Go* shows all that are in
the list with `id="kept"`, whoever has written them, up to 190.

**History**: *Go → History* shows the pages from the network that Web has shown,
by day, the newest first. They are in the file `/web/history`, with a line for
each visit: the time, the address and the title. Words that you have searched
for are in there as well, since they are a part of the address. Pages from the
disk, pictures in pages, and what couldn't be loaded aren't. When the file has
64 KB, the older half goes. *Clear History* on that page deletes it, and *File →
Edit* leads to its text, where you can take out single lines. Whoever can use
this computer can read it, and while `serve` runs, so can others, like all
files. If the disk is full, the history only has a gap.

**Pictures** come after the text, first those in the window and shortly below
it, and others when you scroll there. Until one is there, its room is kept, with
the text that describes it, if the page tells how large it is. When a page
doesn't and its pictures come, what you are reading stays where it is. As long
as some are coming, the last button is a cross: it stops them, and so does Esc.
Then no more are asked for, and those that are here stay. Web reads GIF (the
first picture of one that moves), PNG, JPEG, and BMP as Paint writes it, all in
black and white: grey becomes a pattern of dots. What is wider than the window
gets smaller, and with the window it changes its size; nothing can be seen
larger than that. A picture that is a link has a line around it; the parts of
one that lead somewhere are links with their names, beside or below it. One that
can't be had is only its text in a frame, or nothing if it has none, or the word
"picture" if it is a link. So is one that would be all white, such as white
letters for a black page, one in a file of more than 2 MB, and one that this
computer has no memory for. What you have seen stays for when you go back there,
up to 1 MB for all windows together, as long as nothing else needs that memory.
Then what you haven't seen for the longest time goes, and is loaded once more
when you do.

The address of a picture itself is a page with nothing else. For one on the disk
that Paint can read, *Edit* leads there.

What isn't a page, such as a `.zip` file, can be saved: that goes into the
folder `/Downloads`, with a number behind its name if there is one like it
already. Letters that OctoOS doesn't have in names, such as Japanese ones,
become `_`. It can be as large as there is room on the disk. If it is stopped,
or the connection breaks, nothing of it is left. Texts and the like (`.txt`,
`.json`) are shown as they are. If many pages are loaded at the same time, or
more than four files are saved, some windows wait for their turn.

In a window of another width, the lines are broken anew, and the same text stays
at the top. A text with lines of 80 characters fits into the widest one.

**Pages of your own**: `/web/page.html` tells how to write one. *File → Edit*,
or Ctrl-G, shows the text of a page from the disk in Notes, and for a text with
a name that ends in `.html`, Notes has *Show* in the same place, which leads
back to Web. If its file gets another name in a window for files, a page goes
along. Pictures in it can be on the disk, too, such as those from Paint. A link
to a folder leads to a page with a button that opens it.
[Share](#share) lets browsers read them. (OctoOS can't call itself, so the way
to your own pages is their path, not `http://127.0.0.1/`.)

Of HTML, Web knows headings, paragraphs, `br`, `hr`, `center`, `blockquote`,
lists with dots, numbers and terms, `pre` and `code`, bold, raised, lowered and
struck out text, links, also to places in a page (`#name`), and tables: their
columns are below each other as long as all cells but the last ones are short,
and otherwise the cells follow each other. Forms have fields, with one line each
and a hint in grey while they are empty, if the page has one, boxes to tick,
also with a click on the words behind one, buttons, and lists to choose from. A
list opens like a menu, by pressing and letting go or with two clicks; what
doesn't fit on the screen scrolls when the mouse is at its edge. If more than
one thing can be chosen in it, it stays open until you click elsewhere. The
parts of a page with frames are links. Tags that nobody knows, or that are in
the wrong place, do no harm. The letters can be UTF-8 or those of Western Europe
before it (ISO 8859-1, windows-1252); what the fonts don't have is a box.

Of a page, 1 MB is read at most, and of more than 100,000 lines only the first
part is shown: its end says so then. As all windows together have less than
4 MB, a second one of that size may not fit: then a page says that instead. On a
computer with 4 MB of memory, about 500 KB are the most.

#### Who is this site?

Most sites want `https` today: then all that goes over the wire is encrypted,
and the site has to prove first who it is. A small lock before the address says
that the page has come so. It tells nothing about what is in the page, only that
it is from this address, and that nobody on the way has read or changed it. An
arrow in its place says that a link leads there, or that the page from there is
still on its way: only without it, the address is that of the page below. The
pictures of a page with a lock have come encrypted, too: for them, Web asks with
`https` even if the page says `http`. What counts in an address is how the name
of the site ends: whoever has `example.com` can put anything in front of that,
such as the name of another site. So if an address is too long for the window,
the end of the name stays.

To prove that, a site shows a certificate: somebody whom OctoOS knows vouches
for the name of the site, until a certain day. If that isn't all as it should
be, because the day is over, it is for another name, or nobody known vouches for
it, a page says so, and Web shows nothing from there: somebody could be in
between. There is no button to go on all the same. If a site only has old
encryption that isn't safe any more, or none, it can't be had with `https`
either. The page about that offers the same address with `http`, which everybody
on the way can read, unless the site itself has sent you from there to `https`.
`fetch` says the reason in one line.

What you should know before you rely on it:

- This encryption was written for OctoOS, from the standards alone. It has been
  compared with that of others in very many cases, but nobody from outside has
  looked for its mistakes. It is there so that sites open. Don't send anything
  through it that has to stay a secret.
- Whether somebody has taken a certificate back before its day isn't checked,
  and neither are the public lists of all certificates (Certificate
  Transparency). Other browsers do some of that.
- Some sites, mostly small ones, forget to send one of the certificates that
  lead from theirs to somebody who is known. Other browsers get it from
  elsewhere, so their owners don't notice. OctoOS doesn't do that, and says that
  nobody known vouches for the site. Then it is a mistake, and no attack; but
  from here they look the same.
- OctoOS knows those whom Mozilla accepts for its browser, 113 of them. They are
  in the file `/bin/roots.pem`, which is as old as your OctoOS, and whoever
  changes it changes whom OctoOS believes. Some of them may vouch only for sites
  of one country in Mozilla's browser; OctoOS doesn't know that. If the file is
  missing or broken, no page comes with `https`. Running programs, such as the
  desktop, may still know what was in it.
- The day comes from the computer's clock. If that is wrong, sites seem to have
  no valid certificate; the page about it says what day the clock says it is.
  OctoOS can't set it: in QEMU it goes by the computer that QEMU runs on. Nobody
  tells OctoOS its time zone, so a certificate is good for as long as its day
  lasts anywhere on Earth.
- It speaks TLS 1.3 and 1.2, with ChaCha20-Poly1305 or AES-GCM, X25519, P-256 or
  P-384 for the keys, and signatures of ECDSA or RSA with 2048 to 4096 bits.
  Nearly all sites have some of that.
- On a slow computer, each page takes a moment longer, since every connection
  begins with a good deal of calculating.

### Save as PDF

*File → Save as PDF*, or Ctrl-P, makes a file of what a window of Notes, BASIC,
Paint, Sheet or Web shows, for other computers, where it can be read, printed
and sent to somebody. With [Share](#share) it gets there; OctoOS itself can't
show it. It asks for a name as *Save As* does, but that only makes the PDF: what
is in the window counts as saved or not as before.

On paper it looks as it does on the screen, with the same letters and 72 dots in
an inch, as from the first printers for such windows. But the letters are sharp
at any size, and they are a text: one can look for a word in it or copy it, also
what is only a box here. The pages fit on A4 and on US Letter, and if there are
several, they have numbers.

| | |
|---|---|
| a text | has lines as long as the paper is wide, whatever the window is |
| a program | has its own letters, 80 in a line |
| a picture | is in the middle, and smaller if it doesn't fit |
| a sheet | has its rows and lines, but not their numbers and the letters of the columns. If it is wider than the paper, all rows come first with as many columns as fit, and then with the next ones |
| a page from Web | has the same lines as in its window, and is up to a quarter larger. All of it is there, with what you have typed: pictures that you haven't scrolled to are loaded first, and if there isn't room for all of them at the same time, once more when it is their turn. No page ends within a line, or within a picture that fits on one. Links to the network can be clicked there |

What takes long shows how far it is, and *Stop* ends it. If it is stopped, or the
disk is full, no half of a file stays, and one that had that name before is as
it was.

### Share

With this, files get out of OctoOS and into it while it runs. Open *Share* in
the menu at the left end, and then the address in its window,
http://localhost:8080/files/, in a browser on your computer. The page there
shows what is on the disk. A click on a name shows the file, if the browser can
do that, and *Save* beside it puts it on your computer. *Put files into OctoOS…*
is for the other direction, and files can also be dropped anywhere on the page.
All of them go into the folder `/Downloads`. The window says what was taken or
has come last.

All that works as long as the window is open, and not before or after. What is
on its way when you close it has to be sent again.

- New files never take the place of others: the second `photo.jpg` becomes
  `photo 2.jpg`. Nothing else on the disk can be changed or deleted in this way.
- A file comes as a whole or not at all. If there isn't enough room for it on
  the disk, the page says so before it is sent. Folders can't be put there, only
  the files in them.
- Letters that OctoOS doesn't have in names, such as Japanese ones, become `_`.
- The page doesn't show `/bin` and the trash, but who knows a path in there can
  read it. Two visitors can get something at the same time, and others wait for
  their turn.
- There is no password. With QEMU's own network, as `make run` and the container
  have it, only programs on your computer can get there. In any other network
  the window shows the address that OctoOS has in it, and everybody there can
  read all files while the window is open.
- Pages on the web can't read your files through your browser, send any, or find
  out which ones there are. For that, OctoOS only answers to the name
  `localhost` and to numbers, a link on another site can only lead to the first
  page, and scripts in a page from the disk don't run when you look at it there.

Other programs on your computer can do the same, such as `curl`:

```sh
curl -T a.txt http://localhost:8080/files/
curl -O http://localhost:8080/files/letters/ada.txt
```

In the shell, [`serve`](#user-programs) does it without a window.

### Settings

*System → Settings* has five things to choose. Each works as soon as you click
on it, and is kept for the next start.

- **Background**: what is to be seen behind the windows.
- **Keyboard**: the layout, for the windows and for the text screen. `keys` in
  the shell changes it only until the computer is switched off, unless you
  click here on the one that is marked then.
- **Sound**: without it, no program can be heard. The games still show what
  their own key M has set.
- **Start with the windows**: the computer goes straight to the desktop. *Text
  Screen* leads to the text as ever, and so does any key in the second before
  the windows come.
- **Clock**: the two arrows put the time forward or back by half an hour, for
  files and programs as well. It is the difference to the computer's clock that
  is kept, so when summer time begins or ends, that takes two more clicks.

All this is in the text file `/settings`. The first click makes it, and you can
also write it yourself (Notes would call a new one `settings.txt`):

```
keyboard de
sound off
windows yes
background 14
clock +2:00
```

The keyboards have the names that `keys` lists. The backgrounds are 0 (white),
5, 4, 3, 2 (greys, from the lightest to the darkest), 1 (black), 8 (lines), 13
(bricks), 14 (waves) and 15 (scales); without that line it is 3. The numbers
between them are patterns that the window leaves out, as they are restless
behind names and windows. The clock goes from -23:30 to +23:30, also by single
minutes. If one of these five words, in small letters, is followed by something
that makes no sense, that line isn't used, and the text screen says so. Lines
about anything else are ignored without a word.

The file is read when the computer starts, before `/startup`: if that has a line
with `keys`, this one counts. The window changes only the lines of what you
click on. When the file is changed in another way, it goes on showing what is so
now, and only *Start with the windows* goes by the file.

If the file can't be written, because the disk is full for example, a dialog
says so. What you choose then lasts only until the computer is switched off,
even if there is room again later, and *Start with the windows* can't be changed
at all. A folder of this name, or a file of more than 4 KB, is never used or
changed.

## Building

Requires `gcc` (with 32-bit codegen, standard on x86-64 Linux), `nasm`,
GNU `make`, `dosfstools` (`mkfs.fat`), and `mtools` (`mcopy`); running and
testing also need QEMU (`qemu-system-i386`), and testing the program `openssl`.

```sh
make            # produces os.img
make clean      # removes what was built, but not disk.img with your files
```

## Running

```sh
make run        # QEMU, serial console on stdio (headless)
make run-vga    # QEMU with its window, for the desktop, and stdio as well
```

Ctrl-C and the other keys go to OctoOS. To leave QEMU, type `shutdown`. Ctrl-]
and then x ends it as well, but that, or closing its window, is like pulling the
plug: what is saved stays, and what was just being written is lost. The editor,
`more` and the games need a terminal of at least 80x24 characters.

In the window, each dot of OctoOS is 2x2 of the screen, which the menu *View*
can change. `GDK_SCALE=1 make run-vga` shows them as they are.

They boot `disk.img`, a copy of `os.img` that keeps the files you save in
OctoOS. Rebuilding updates only the kernel, what is in `/bin` and this text on
it (so notes of your own don't belong in `/README.md`), and in `/examples` and
`/web` those files that are missing, or still are as an earlier OctoOS has
brought them: `versions.md5` has a list. What you have changed there stays as it
is. For the newest `bricks.bas`, delete yours, shut OctoOS down and start it
again. Links that *Keep This Page* has put into the first page of Web are no
change: the newest page gets them, too. If there isn't enough room for a newer
OctoOS, all on the disk stays as it is, and you are told how much is missing.
Delete `disk.img` to start afresh. Only one OctoOS at a time can run from it.

The network works without any setup: QEMU gives OctoOS an address, which
takes a second at the first use, and passes its connections on. The other way
round, only programs on this computer can reach OctoOS, through the port 8080,
and only while the window [Share](#share) is open there or `serve` runs. If
another program has that port, such as a second OctoOS, this one starts without
it, and a line says so: `make run-vga WEB_PORT=9000` takes another one. Share
knows which one it is from the file `/bin/web-port`, which is written at each
start.

Share is the way to exchange files with OctoOS. Without it, there are two more:

- While it runs, over the network. In a directory with files for OctoOS, type
  `python3 -m http.server --bind 127.0.0.1 8000` on your computer, and in
  OctoOS `fetch http://10.0.2.2:8000/a.txt a.txt`: 10.0.2.2 is your computer.
- While it is off, with mtools: `mcopy -i disk.img@@1M a.txt ::` copies a file
  to its disk, and `mcopy -i disk.img@@1M ::a.txt .` gets one from there.

### In a browser

```sh
docker compose up
```

builds OctoOS in a container, starts it there in QEMU, and shows its screen at
http://localhost:8080/. Only Docker is needed for that. The first time takes a
minute or a few, for a download of less than 200 MB. After that it is there in
seconds, needs about 40 MB of memory and hardly any time of the processor while
nothing happens in it.

It starts with the windows; *System → Settings* can change that, and has the
keyboards, too. *Shut Down* ends the container, and the same command starts it
again. Ctrl-C in the terminal, or `docker compose stop`, is like pulling the
plug: what isn't saved is lost. Closing the page stops nothing, whatever the
browser says about changes: open it again, and all is as it was.

- Some keys belong to the browser, such as Ctrl-W and Ctrl-N, but the menus have
  all that these do. With *Full screen* below the picture, Chrome and Edge leave
  them to OctoOS, and Esc has to be held down to get out again.
- The PC speaker is heard in the page, but browsers keep it silent until you
  have clicked there or typed something. *System → Settings* switches it off.
- The button *Files* below the picture leads to the files of OctoOS, once the
  window [Share](#share) is open there. They can be taken from the page that it
  opens, and new ones put there. Text can't be copied between OctoOS and your
  computer in any other way.
- 10.0.2.2 is the container here, and not your computer. For Web and `fetch`, a
  server on your computer is at 172.17.0.1 with Docker on Linux, if it is
  started like this: `python3 -m http.server --bind 172.17.0.1 8000`. With
  Docker Desktop, your computer is called `host.docker.internal`.
- The clock shows UTC at first. *System → Settings* puts it right, or a file
  `.env` in this directory that says where you are: `TZ=Europe/Berlin`. The line
  `WEB_PORT=9000` there takes another port, also for the files.
- Only this computer can reach the page, as there is no password: whoever sees
  it can use OctoOS, and its network is yours. If it runs on a server, type
  `ssh -L 8080:localhost:8080 server` on your own computer, and the page is at
  http://localhost:8080/ there, too.

The files you save are on a disk of their own, in the volume `octoos_disk`.
`docker compose down --volumes` deletes them. After fetching a newer version,
shut OctoOS down and start it with `docker compose up --build`: what is new gets
onto that disk as with `make run`, and your files stay as they are.

### On a real PC

Write `os.img` to a USB stick, which erases it. Make sure that it is the
right device (`lsblk` lists them), and not a partition of it:

```sh
sudo dd if=os.img of=/dev/sdX bs=1M conv=fsync
```

Then start the PC from it. The files you save are kept on the stick, in an
ordinary FAT16 partition, and no other disk is touched. (Writing a newer
`os.img` to the stick later erases them: copy them first.) The PC needs

- a Pentium or anything after it;
- a BIOS, or a UEFI with "CSM" or "legacy boot" turned on and Secure Boot
  off; many newer PCs don't have that any more;
- a graphics card with VGA text mode, or a serial port;
- a keyboard on PS/2, or on USB if the BIOS makes that look like PS/2 (often
  called "USB legacy support"). The same goes for a mouse, if you want one.

A hard disk or SSD works as well, IDE, SATA or whatever the BIOS can start
from.

So far nobody has tried this on a real PC, only in QEMU: with USB 1.1, 2.0
and 3.0, SATA, virtio and IDE, and with a BIOS that was made to behave oddly.
What to know:

- Don't pull out the stick while OctoOS runs. Everything is written when a
  command ends, but the BIOS can't tell a stick to empty its own memory. So
  use `shutdown`, wait until its light is still, and only then pull it out or
  switch the PC off (`shutdown` can't on most real ones, and says so after a
  second). If the power fails
  while something is being written, a file can be lost, unlike on an IDE
  disk.
- While the disk is busy, a serial line at full speed can lose input, unless
  the terminal program uses hardware flow control (RTS/CTS).
- A stick that is write-protected can only be read. OctoOS says so when it
  starts, and whenever something is to be saved.
- Disks with sectors of 4096 bytes don't work: "disk read error".
- The network needs one of the two kinds of card that OctoOS knows (see
  above). Those are old; most PCs of the last 15 years have others, and no
  wireless one works.

## Testing

```sh
make test           # everything
make test T=robust  # only tests whose name contains "robust"
```

As many tests run at the same time as there are processors;
`TEST_JOBS=2 make test` runs only two.

The tests (`tests/`, Python 3) boot a test image in headless QEMU, type at
the shell over serial and the PS/2 keyboard, move the mouse, look at the VGA
screen, and check the disk afterwards with `fsck.fat` and `mtools`. The test
image has extra programs in `/test`, most of which misbehave on purpose;
`os.img` does not. No test sends anything beyond the computer it runs on: the
network of OctoOS ends at a small one written in Python, which loses, damages
and makes up packets, or at 127.0.0.1.

`tests/boot/oddbios.asm` gives the BIOS habits that real ones may have.

GitHub runs them for every push (`.github/workflows/test.yml`), once with
QEMU emulating the processor and once with KVM, on a real one, each time in two
halves side by side (`TEST_PART=1/2 make test`). For a real processor: `make
test QEMU_ARGS="-accel kvm -cpu host"`. It also starts the
container, looks at its page in Chrome, takes a file and brings one, and
listens:
`python3 tests/container.py`.

## User programs

User programs are static ELF executables linked at `0x40000000` (see
`user/user.ld`), started through `user/crt0.c` (which fetches the
command-line tail via the getargs syscall and passes it to
`main(const char *args)`), and talk to the kernel only through
`int 0x80`. `user/lib.h` has a small library: `malloc`, `printf`, strings,
reading lines, and `next_word` to split the arguments, which knows about
quoted words. `user/inet.h` has the network, `user/http.h` gets things from
web servers without waiting for them, for programs that have more to do,
`user/screen.h` has the screen as a picture with keyboard and mouse, and
`user/game.h` the text screen, keys, sound and high scores for games;
`hello.c`, `fetch.c` and `snake.c` are examples. From `conmode(1)` until
`conmode(0)` or its end a program in the foreground reads single keys and has
the screen to itself; with `conmode(2)`, Ctrl-C still ends it. It should put the
screen in order before `conmode(0)`, since what others have printed follows
then.

Programs can use `float`, `double` and `long double`. They are compiled for
the x87 FPU, not for SSE, so they run on old machines too. `printf` knows
`%f` and `%g` with a width and a precision (`%8.3f`), and `strtod` reads a
number from text; both round correctly, to the last digit. `user/math.h` has
`sqrt`, `pow`, `exp`, logarithms, `sin`, `atan2` and the like. They are never
off by more than one unit in the last place of a double, not even for the
sine of 1e300.

The desktop is one program, made of all files in `user/desktop/`. An
application in it is a file there that knows only `desktop.h`, which tells how
it works, and has a line in the table in `desktop.c`; `clock.c` is a short
example. The fonts and icons are drawings of `#` and `.` in the source.

From 1.0 on, all 1.x run the programs, in C and in BASIC, that were made for
1.0, and read its disks, `/settings`, `/startup` and files. So the system calls
keep their numbers, arguments and structures; what is new gets a new number,
and a call refuses numbers that it doesn't know. `tests/test_stable.py` holds
all of them as they are in 1.0. What is inside the desktop can change, and so
can `user/lib.h`, which is linked into each program.

To add a program, write `user/name.c` and add its name to
`USER_PROGS` in the Makefile. The build copies them into `/bin` on the
filesystem image:

| program | |
|---|---|
| `hello.elf` | hello world |
| `ticker.elf` | background multitasking |
| `greet.elf` | interactive console input |
| `cp.elf` | `cp <from> <to>`: copy a file, however large it is |
| `wc.elf` | `wc [file]`: count lines, words and bytes |
| `grep.elf` | `grep [-i] [-v] [-n] [-c] <text> [file or folder]`: lines that contain a text; put it in quotes if it has spaces. In a folder it looks into all texts there and below, and the name of the file comes first |
| `head.elf` | `head [-n N] [file]`: the first lines |
| `sort.elf` | `sort [-r] [-n] [file]`: sort lines, by their bytes: `Ä` comes after `z` |
| `more.elf` | `more [file]`: a screenful at a time (space: page, Enter: line, q: quit) |
| `edit.elf` | `edit <file>`: full-screen text editor |
| `calc.elf` | `calc [expression]`: calculator, such as `calc 2*(3+4.5)^2` |
| `sleep.elf` | `sleep <seconds>`: wait, for example 0.5 seconds |
| `snake.elf` | `snake [-l level] [-s number] [-t] [-q]`: eat, and don't run into anything |
| `blocks.elf` | `blocks [-l level] [-s number] [-t] [-q]`: fill rows with falling pieces |
| `net.elf` | show the network card, the address, the gateway and the name server |
| `ping.elf` | `ping <host> [-n N]`: how long does an answer take? |
| `fetch.elf` | `fetch <url> [file]`: get something from a web server and print or save it |
| `desktop.elf` | the [desktop](#the-desktop); the shell's `desktop` starts it |
| `serve.elf` | `serve [port]`: a web server for the files on the disk (port 80), as [Share](#share) |
| `basic.elf` | `basic <file>`: run a program in [BASIC](#basic) |

Where a file is optional, the program reads its input instead: `ls | sort`.

Without an expression, `calc` calculates each line of its input: type
`calc` and then one expression after the other, or let it read a file with
`calc < sums.txt`. An empty line or Ctrl-D ends it, and `help` shows what it
knows: `+ - * / % ^` (`-2^2` is -4), functions such as `sqrt(2)`, `ln` and
`log` (base 10), angles in radians, `pi` and `e`, `ans` for the last result,
names (`x = 3`), and numbers such as `1e-3` and `0x1f`. Results have 15
significant digits, and whole numbers up to 2^53 all of them.

`fetch http://example.com/` prints a page, and with a name behind it, such as
`page.html`, saves it there; if that fails, a file that was there before stays.
`fetch http://example.com/ | grep title` looks for something in it. What is
saved can be as large as there is room on the disk. Addresses with `https://`
work, too, if the site can [prove who it is](#who-is-this-site). Without either,
`example.com` is `http://example.com/`; most sites send that on to `https`. Only
IPv4 is known, and only addresses given out by DHCP. In the background `fetch`
doesn't show how far it is.

`serve` does what the window [Share](#share) does, and prints a line for each
visitor: it can't change any file, but shows all of them to everybody who can
reach the machine, and takes new ones into `/Downloads`. Ctrl-C stops it, or
`kill` with its number if it was started with `serve &`. It takes care of five
visitors at a time, and others wait for their turn. The files can be of any
size. A visitor has 5 minutes for his, and more for a large one, but who takes
or sends nothing for 20 seconds has to go if others need the place. A file whose
name doesn't tell its type, such as `/startup`, is shown as text if it begins
like one.

In QEMU, `ping` may only get answers from 10.0.2.2, which is the computer that
QEMU runs on.

The editor shows its keys on the bottom line: Ctrl-S saves, Ctrl-O saves
under another name, Ctrl-Q quits, Ctrl-F finds (Ctrl-G again), Ctrl-K cuts
lines and Ctrl-U pastes them. Tabs, line endings, bytes that aren't UTF-8 and
characters it can't display are kept as they are; the latter two are shown as
a `?` in reverse. It edits files up to 1 MiB, as it has all of the text in
memory. Ctrl-L draws the screen again, and what was there before is back when
the editor ends.

Ctrl-Z undoes and Ctrl-Y redoes, one action at a time: a run of typed
characters, an Enter, a run of Backspaces, Deletes or Ctrl-Ks, one Ctrl-U,
or a whole text pasted in the terminal. Moving the cursor or saving ends a
run. A new edit takes the place of what was undone. The editor remembers up
to 2000 actions and 1 MiB of erased text; beyond that it forgets the oldest,
and all of them if the text needs the memory.

The games are played with the arrow keys or W, A, S and D, on the screen or in
a terminal. P pauses, M switches the game's sound on and off (nothing is heard
if the [settings](#settings) have none), Q pressed twice or Ctrl-C quits, and
Ctrl-L draws the screen again if the terminal has lost it.
What programs in the background print meanwhile is shown after the game. `-l 5`
begins at level 5 of 10, `-q` without sound, and `-s 7` gives the same game
every time. With `-t` nothing moves without a key, for slow connections and for
thinking. The five best scores are in `/snake.hi` and `/blocks.hi`; those of
games with `-t` don't count. Remove the file to begin again.

The sound comes from the PC speaker. [In a browser](#in-a-browser) it is there
by itself. With `make run-vga`, QEMU plays it only if it is told where, with
`pa`, `pipewire`, `alsa` or whatever `qemu-system-i386 -audiodev help` lists:

```sh
make run-vga QEMU="qemu-system-i386 -audiodev pa,id=a -machine pcspk-audiodev=a"
```

## Layout

```
Makefile           builds the disk image, runs it and the tests
examples/          programs in BASIC and a sheet, for the folder /examples
web/               the first page of Web, and one about writing pages
versions.md5       what these files have been so far, for older disks
certificates/      whom OctoOS believes when a site says who it is: Mozilla's
                   list as roots.pem, and what makes that from a newer one
Dockerfile         a container with QEMU and OctoOS in it,
compose.yaml       and how to run it
container/         what it does when it starts, and its pages: screen, sound,
                   and one that waits for the files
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
kernel/gfx.c       the VGA as a picture of 512x342 dots, and the pointer on it
kernel/screen.c    who has the screen as a picture, and the events for it
kernel/serial.c    COM1 UART driver
kernel/console.c   VGA+serial mux, input ring buffer, kprintf
kernel/keyboard.c  PS/2 keyboard (scancode set 1) and its layouts
kernel/mouse.c     PS/2 controller and mouse, and the pointer of QEMU's window
kernel/timer.c     PIT at 100 Hz, and the PC speaker on it
kernel/rtc.c       date and time from the CMOS clock
kernel/disk.c      finds the disk OctoOS was started from, picks its driver
kernel/ata.c       ATA PIO driver (primary master, LBA28 read/write)
kernel/biosdisk.c  driver for all other disks, through the BIOS
kernel/bios.c      lends the BIOS timer, interrupts and FPU for a call
kernel/realmode.asm  to real mode and back
kernel/fat.c       FAT16: subdirectories, cwd, read/write/delete/move/mkdir,
                   and the check at the start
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
kernel/shell.c     command shell
kernel/string.c    mem*/str* routines
kernel/linker.ld   links the kernel as a flat binary at 0x10000
kernel/e820.h      the memory map that the boot sector got from the BIOS
kernel/io.h        ports, interrupts on and off, the CPU's clock
kernel/nic.h       what the driver of a network card has to offer
kernel/*.h         what the .c file of the same name offers to the others
user/syscall.h     user-mode syscall wrappers
user/screen.h      the screen as a picture, keyboard, mouse, files, machine
user/user.ld       links the programs at 0x40000000
user/crt0.c        user program entry (fetches args, calls main)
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
user/*.h           what the .c file of the same name offers to the programs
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
  window.c         windows, the mouse, and the loop with all events
  menu.c           the menu bar, and lists that open like a menu
  dialog.c         questions, and how far long work is
  field.c          a line to type in, and the clipboard
  files.c          the windows for files; disk.c: copying, moving, deleting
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
  desktop.c        the icons, commands for all, and the start
user/*.c           the other programs
tests/octo.py      drives a QEMU machine: serial, keys, mouse, screen, disk
tests/desktop.py   finds texts on the desktop's screen, and clicks there
tests/pdf.py       reads the files of Save as PDF, and draws their pages
tests/netpeer.py   the other end of the network cable, for the tests
tests/certificates.py  sites with https, and certificates for them; insider.py:
                   somebody in between who can even change what is encrypted
tests/run.py       test runner
tests/container.py starts the container, looks at its pages and listens to it
tests/test_*.py    the tests
tests/user/*.c     programs for the tests, most misbehave on purpose
tests/boot/*.asm   a BIOS that misbehaves
.github/workflows/test.yml  has GitHub run the tests for every push
```

## Licence

OctoOS is under the MIT licence: see `LICENSE`. Use it, change it and pass it
on as you like, as long as that text stays with it.

`certificates/roots.pem`, which is `/bin/roots.pem` in OctoOS, is the list of
certificates of Mozilla, under the
[Mozilla Public License 2.0](https://www.mozilla.org/MPL/2.0/). The container
fetches QEMU, nginx and noVNC from Ubuntu. They have licences of their own.
