# What is new in OctoOS

OctoOS is a small operating system with windows in black and white, in the
spirit of the computers of 1984. It runs in a window or in the browser of your
own computer. This is what each version has brought, the newest first.

## 1.0, not released yet

- **Sheet**: a spreadsheet, for what a household costs or how a class has done.
  It calculates with cells and sums, sorts, and opens and saves the tables of
  other programs (`.csv`).
- **Save as PDF** puts a note, a picture, a page or a sheet on paper, as it
  looks on the screen, to print it or to send it to somebody.
- **Share**: while its window is open, the browser of your computer takes files
  out of OctoOS and puts new ones into it.
- **Web** has a menu *Go* with the pages that you have kept, and a history.
  *Find* looks for a word, in Notes and Sheet as well.
- **Files** can undo what was last moved, renamed, copied or thrown away. With
  Ctrl held, dragging makes a copy, and the list can be sorted by date. *Find*
  looks for a word in all that is in a folder. When something is saved, its
  folder is chosen from a list.
- **Your files are looked after**: each start looks for damage on the disk, such
  as from a power cut, and repairs it or says what is broken. Who types
  `shutdown` with unsaved work in a window is told first.
- **The clock** can be put right in Settings, and the window Clock shows the
  date.
- **Help** in the first menu leads to a guide to all of this. At the command
  line, `help ls` explains one command, and `grep` looks through folders.
- **A download** with the finished disk: with QEMU, one command starts it.
  `update.sh` in there brings older disks up to date.

If you come from 0.9:

- Your disk comes along: `update.sh`, `make run` and the container bring it up
  to date, and your files and settings stay as they are. What goes are the files
  `hello.txt` and `lorem.txt` and the programs `hello`, `ticker` and `greet`,
  which were there for our own tests, unless you have changed them. The guide
  takes the place of `README.md`, and *Help* leads to it.
- A new disk begins with the windows. Yours begins as it did: *System →
  Settings* can change that.
- New windows are called "New Note" or "New Picture" and not "Untitled".
- From now on, things stay: programs, disks, settings, sheets and programs in
  BASIC of 1.0 go on working with all later versions 1.x.

## 0.9, 2027-01-01

- Web shows pages from addresses with `https`, and looks whether a site is what
  it says it is. What encrypts that was written from scratch.
- Web shows pictures (GIF, PNG, JPEG and BMP) in pages, in black and white dots,
  and forms can have lists to choose from.
- Programs in BASIC can handle their own mistakes, with `ON ERROR`.
- `fetch` gets files from addresses with `https`, too.
- An older disk gets the newest examples and pages, except for those that you
  have changed.

## 0.8, 2026-12-31

- Web, a window for simple pages from the network or from the disk, with links
  and forms. *Keep This Page* puts one on its start page.
- Pages of your own: write one in Notes, and see it in Web.
- Programs in BASIC can save and load files. The shopping list, a new example,
  does.
- With `docker compose up`, the sounds of OctoOS are heard in the browser.
- An older disk gets the examples that it doesn't have yet.

## 0.7, 2026-12-30

- BASIC: write a program in a window and run it there, with lines, circles,
  colours of grey, sound, keys and the mouse. Examples to play with and to
  change are in the folder `examples`.
- The menu *Windows* lists all open windows.
- Files of any size can be copied, also if they don't fit into the memory.
- `docker compose up` shows OctoOS in a browser, without installing anything
  but Docker.
- Room on the disk that a power cut has left to nobody comes back at the next
  start.

## 0.6, 2026-12-30

- Paint: draw with pencil, brush, lines, shapes, patterns, a can and letters,
  cut out pieces and move them, and save pictures as `.bmp`.
- Settings: the keyboard, the sound, the pattern of the desktop, and whether
  OctoOS begins with the windows.
- Copying, moving and deleting a lot shows how far it is, and can be stopped.
- The Delete key moves files to the trash.
- *Shut Down* asks about all unsaved texts before it closes the first window.

## 0.5, 2026-12-29

- The desktop: windows, menus and icons for a mouse, in black and white. Type
  `desktop` to get there.
- Files: a window for each folder, with dragging, renaming, and a trash from
  which things can be taken out again.
- Notes: texts in windows, with cut, copy, paste and undo.
- Terminal: the command line in a window.
- A calculator, a clock and a puzzle.
- All of it works without a mouse, too: Ctrl with the arrows moves the pointer.

## 0.4, 2026-12-28

- The network: `fetch` gets a file from a web server, `serve` shows yours to a
  browser, and `ping` asks whether somebody is there.
- Letters of Europe's languages in names, in texts and at the prompt, and
  keyboards of several countries.
- Two games, `snake` and `blocks`, with sound and a list of the best.
- Scripts: files with commands in them, and `/startup`, which runs at each
  start.
- OctoOS also starts from disks that only the BIOS knows, such as USB sticks.

## 0.3, 2026-12-28

- A text editor for the whole screen, `edit`, with undo and redo.
- Long names for files, and the Tab key completes them.
- New programs: `grep`, `head`, `sort` and `more`, and `calc`, a calculator with
  decimals.
- Files have a date and a time, and `mv` renames and moves them.
- What couldn't be written to its end isn't saved, so no half of a file takes
  the place of a whole one.
