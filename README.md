# OctoOS

OctoOS is a small operating system with windows, menus and icons in black and
white, in the spirit of the computers of 1984.

![The desktop of OctoOS: a menu bar with an octopus at its left end, the disk and the trash at the right, and windows with a drawing, a folder and a letter](pictures/desktop.png)

It is written from scratch in C and assembly: the kernel, the files, the
network, the windows, and all that runs in them. It is for 32-bit x86, and needs
4 MB of memory. So far it has only been tried in a virtual machine, QEMU, which
shows it in a window or in your browser.

## Try it

There are three ways. In each of them the desktop comes up after a few seconds,
with a page of help, and what you save is still there the next time. *Shut Down*
in the menu *System* ends it.

**With the finished disk.** Get [QEMU](https://www.qemu.org/download/), and
`octoos-1.0.zip` from [the
releases](https://github.com/Corricke/psychic-octo-journey/releases). Unpack it,
and in a terminal, in its folder `octoos-1.0`:

```sh
cp -i octoos.img my-disk.img
qemu-system-i386 -drive format=raw,file=my-disk.img -rtc base=localtime -cpu qemu32,+rdrand -nic user,hostfwd=tcp:127.0.0.1:8080-:80
```

The first line makes a disk of your own, and is for the first time only. From
then on, the second one starts OctoOS, in a small window: QEMU's menu *View*
makes it larger. On Windows, the first line is `copy octoos.img my-disk.img`,
and the folder of QEMU, such as `C:\Program Files\qemu`, has to be in the Path.

**In your browser**, with [Docker](https://docs.docker.com/get-docker/) and git:

```sh
git clone https://github.com/Corricke/psychic-octo-journey
cd psychic-octo-journey
docker compose up
```

The first time takes a few minutes. When the terminal says "OctoOS is at
http://localhost:8080/", open that address.

**From the source**, on Debian or Ubuntu:

```sh
sudo apt install git gcc make nasm dosfstools mtools qemu-system-x86
git clone https://github.com/Corricke/psychic-octo-journey
cd psychic-octo-journey
make run-vga
```

It is built in less than a minute, and then QEMU's window opens.

## What is in it

- **Files**: a window for each folder, with a trash, Undo and a search.
- **Notes** for writing, and **Paint** for drawing.
- **Sheet**: a spreadsheet, which also opens and saves `.csv`.
- **BASIC**: programs of your own, with pictures, sound and the mouse.
- **Web**: simple pages, from the network and your own.
- **Share**: files from your computer into OctoOS, and out of it.
- **Save as PDF**, for notes, pictures, sheets and pages.
- A calculator, a clock, a puzzle and three games.
- **A command line** with pipes, scripts and a text editor.

<p>
<img src="pictures/paint.png" width="49%" alt="Paint, with its tools at the left, the patterns below, and a part of a picture, 8 times as large">
<img src="pictures/sheet.png" width="49%" alt="Sheet, with what a household gets and spends in each month, and the sums below">
<img src="pictures/basic.png" width="49%" alt="A game in BASIC, with a ball, a paddle and rows of bricks, in front of the text of its program">
<img src="pictures/web.png" width="49%" alt="Web, with a page about a harbour that has a picture, a table and a link">
</p>

[The guide](GUIDE.md) explains all of it, beginning with [the first five
minutes](GUIDE.md#the-first-five-minutes). It is also in OctoOS: *Help* in the
menu with the octopus.

## Your files

All that you save is in one file on your computer: `my-disk.img`, or `disk.img`
with `make`, or the volume `octoos_disk` with Docker. A copy of it is a
[backup](GUIDE.md#your-disk-backups-and-newer-versions). To get single files out
or in, open *Share* in OctoOS, and then http://localhost:8080/files/ in the
browser of your computer. A newer OctoOS [keeps your
files](GUIDE.md#a-newer-octoos).

## What it can't do

- It has no users and no passwords, and every program can read and change every
  file.
- Its encryption for `https` was written for it too, and nobody from outside has
  checked that. Don't send anything secret through it.
- Web is no browser for today's web: nothing that needs scripts or a password
  works.
- It doesn't know other letters than those of Western Europe in its windows.

More about that is in [what OctoOS doesn't protect you
from](GUIDE.md#what-octoos-doesnt-protect-you-from).

## More

- [GUIDE.md](GUIDE.md): how to use it, with all words of BASIC and all commands
- [CHANGELOG.md](CHANGELOG.md): what is new in each version
- [TECHNICAL.md](TECHNICAL.md): how it is made, tested and released
- [CONTRIBUTING.md](CONTRIBUTING.md): if you want to change something
- [The issues](https://github.com/Corricke/psychic-octo-journey/issues), for
  what goes wrong

## Licence

OctoOS is under the MIT licence: see [LICENSE](LICENSE). Use it, change it and
pass it on as you like, as long as that text stays with it.

`certificates/roots.pem`, which is `/bin/roots.pem` in OctoOS, is the list of
certificates of Mozilla, under the [Mozilla Public License
2.0](certificates/MPL-2.0.txt). The container fetches QEMU, nginx and noVNC from
Ubuntu. They have licences of their own.
