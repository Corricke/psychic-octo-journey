# The OctoOS guide

What OctoOS can do, and how it is done. The first two chapters are worth reading
from the beginning; the others are for when you need them. To get OctoOS
running, see [Starting OctoOS](#starting-octoos). In OctoOS itself, *Help* in
the first menu leads to this text.

- [The first five minutes](#the-first-five-minutes)
- [Windows, menus and keys](#windows-menus-and-keys)
- [Files and the trash](#files-and-the-trash)
- [Notes](#notes): writing
- [Paint](#paint): drawing
- [Sheet](#sheet): numbers and tables
- [Web](#web): simple pages, from the network and your own
- [Calculator, Clock, Puzzle](#calculator-clock-puzzle)
- [Share](#share): files out of OctoOS and into it
- [Save as PDF](#save-as-pdf)
- [Settings](#settings)
- [BASIC](#basic): programs of your own
- [The command line](#the-command-line), with its programs, games and scripts
- [Starting OctoOS](#starting-octoos)
- [Your disk, backups and newer versions](#your-disk-backups-and-newer-versions)
- [What OctoOS doesn't protect you from](#what-octoos-doesnt-protect-you-from)

## The first five minutes

![The desktop of OctoOS: a menu bar with an octopus at its left end, the disk and the trash at the right, and windows with a drawing, a folder and a letter](pictures/desktop.png)

When OctoOS has started, you see the desktop: a bar with menus at the top, the
disk, called OctoOS, at the right, and the trash below it. On a new disk, a page
with some help is open as well. You can close it with the small box at the left
end of its title.

1. **Write something.** Click on the octopus at the top left, and then on
   *Notes*. An empty window opens. Type a few words.
2. **Save it.** Press Ctrl-S, type `hello` and press Enter. The title of the
   window is "hello.txt" now.
3. **Find it again.** Double-click on the disk at the top right: that is two
   clicks, one quickly after the other. A window shows what is on it, with your
   text among the folders.
4. **Throw it away, and get it back.** Hold the button on hello.txt, drag it
   onto the trash and let go. Then press Ctrl-Z, and it is back in its place.
5. **Play.** Double-click on the folder `examples`, and in there on
   `bricks.bas`. That is a game, and what you see is its text. Press Ctrl-G to
   run it. The mouse moves the paddle, and a click throws the ball. Close its
   window when you have had enough.
6. **Draw.** In the same folder, double-click on `harbour.bmp`, and draw
   something into the picture.
7. **Switch off.** Choose *Shut Down* in the menu *System*. If something isn't
   saved, you are asked first.

## Windows, menus and keys

**Menus** open with a click, and another click chooses. Or hold the button down
from the title to the item. What is grey isn't possible at the moment. The first
menu, the one with the octopus, has all the applications; the others are for the
window in front. Some windows have a menu of their own in the place of *View*,
such as *Go* in Web.

**Windows** come to the front when you click on them. Drag a window by its
title. The box at the left end of the title closes it. Many have a box at the
bottom right that changes their size, and a bar at the right to scroll. The menu
*Windows* lists all that are open, with a tick at the one in front; choose one
to bring it there.

A dot in front of the name in a title says that something hasn't been saved.

**Dialogs** ask or tell something. Enter is the button with the thick ring, and
Esc is *Cancel*.

Most things can be done with keys, too:

| Keys | |
|---|---|
| Ctrl-N, Ctrl-O | something new, as the first line of *File* says; open |
| Ctrl-S, Ctrl-W | save; close the window |
| Ctrl-Z, Ctrl-Y | undo; redo |
| Ctrl-X, Ctrl-C, Ctrl-V | cut; copy; paste |
| Ctrl-A | select all |
| Ctrl-F, Ctrl-K | find; find the next place |
| Ctrl-P | save as PDF |
| Ctrl-G | run a program, or stop it. In Web it is *Edit*, and for a page in Notes *Show* |
| Ctrl-E | the next window, and so on, one after the other |
| Ctrl-D, Ctrl-I, Ctrl-R | for files: duplicate, get info, rename. Sheet has [others](#the-menu-cells) |

The menus show these keys, with `^` for Ctrl. In an open menu, the arrows, Enter
and Esc work as well. In the [Terminal](#the-terminal), all keys go to the
program in there. And if you see OctoOS [in your browser](#in-a-browser), Ctrl-N
and Ctrl-W belong to that: use the menus instead.

**Without a mouse**, Ctrl with an arrow moves the pointer, faster if you hold it
and dot by dot if you hold Shift, too. Ctrl with the space bar is the button.

*System → Text Screen* closes the windows and leads to the [command
line](#the-command-line) on the whole screen, and `desktop` leads back.
*Restart* and *Shut Down* are in the same menu. If the windows don't react to
anything for more than 5 seconds, `Ctrl-\` ends them, with all that isn't saved,
and you are at the command line.

OctoOS has the letters of Western Europe and many signs. Others, such as Greek
or Japanese ones, are shown as small boxes, and stay as they are in your files.

## Files and the trash

A double click on the disk shows what is on it, and one on a folder what is in
there. Each folder has a window of its own. The line at the top says how many
things are in it, and how much of the disk is used and free. What changes in the
folder is seen at once, also when a program or the command line has done it.

On a new disk, `examples` has programs, a sheet and a picture to play with, and
`web` the pages that come with OctoOS, such as this guide. In `bin` are its
programs: leave that as it is.

*View* shows a folder as icons, as a list with sizes and dates, or as such a
list *by Date*, with the newest at the top. Otherwise folders come first. Each
window keeps what it has, and a folder that is opened from it looks the same.
The disk and the trash look as you have chosen last, also after the next start.

| To | |
|---|---|
| select | click. With Shift it is one more, or one less. Or drag a frame over the white, or use the arrows or the first letters of a name |
| open | double click, Enter or *File → Open*. Up to 20 at once |
| run | *File → Run* or Ctrl-G, for a program in BASIC. *Open* shows its text |
| move | drag it onto a folder, a window, the disk or the trash. What it would fall on turns black |
| copy | drag it with Ctrl or Alt held when you let go (without a mouse, only Alt). Or *File → Duplicate*, for the same folder. Nothing is copied into the trash |
| rename | click on the name of what is selected already, or *File → Rename*. Enter or a click elsewhere takes the new name, Esc leaves the old one |
| throw away | drag it onto the trash, or the Delete key (on a Mac, fn and delete) |
| take it back | *Edit → Undo* or Ctrl-Z |
| find | *Edit → Find* or Ctrl-F |
| make a folder | *File → New Folder*. It goes into the window in front, or on the disk |
| know more | *File → Get Info*: the kind, the size, the date and the place. For a folder it is the size of all that is in it |

A copy beside the original is called "text copy.txt". A folder is copied with
all that is in it.

**Undo** takes back the last thing that was done with files: moving, renaming,
copying, a new folder or the trash. It doesn't matter which window of files is
in front. What was thrown away goes back to where it came from. A copy goes into
the trash, and a new folder goes away if it is still empty. Ctrl-Z once more
does it again. There is one step, even if that was about hundreds of files, and
it lasts until the windows end or the trash is emptied. If something has changed
meanwhile, a dialog says what can't be put back, and why, and that stays as it
is.

**Find** asks for a word, or several, and opens a window with all that has them
in its name or its text: in this folder and in all folders in there, but not in
the trash. You can go on working while it searches. A double click opens what
was found, and then Ctrl-K goes to the place in the text. The list doesn't
follow later changes, and what has been moved since then can't be opened from
it. Ctrl-K in the window of the folder looks for the same word again, and makes
a new list.

**The trash** is a folder like others: open it to get something out again.
*System → Empty Trash* deletes all that is in there for good, after a question.
If the disk is so full that there is no room for a trash, you can delete
something at once instead.

### What opens with what

The end of a name tells what a file is.

| Name | Opens in |
|---|---|
| `.txt`, and any other text | [Notes](#notes) |
| `.bas` | [BASIC](#basic) |
| `.bmp` | [Paint](#paint) |
| `.sheet`, `.csv` | [Sheet](#sheet) |
| `.html`, `.htm` | [Web](#web), and so do the pictures `.gif`, `.png` and `.jpg` |
| `.elf` | the [Terminal](#the-terminal), as it is a program. The games are `snake.elf` and `blocks.elf` in the folder `bin` |

OctoOS can't show anything else, not even the PDF files that it makes itself:
those are for other computers.

A name can have up to 240 letters, fewer if some have accents. It can't contain
any of `" * / : < > ? \ |`, and can't end with a dot or a space. Small and
capital letters are the same. If another computer has put a longer name on the
disk, or one with letters that can't be typed in OctoOS, it is shown in a short
form, such as `LONGNA~1.TXT`.

### What can't get lost

- Moving never replaces anything. If there is something of that name already, it
  stays, and a dialog says so.
- What can't be copied completely isn't copied at all. Only if the power fails
  while a folder is copied, a part of the copy may be there, and nothing tells
  you: delete it, and copy once more.
- When something is saved over an older file, that one is given up only when the
  new one is complete. So if the disk is full or the power fails, the old one is
  still there.
- Before you move or rename `bin`, where OctoOS looks for its programs, it asks.
- Each time OctoOS starts, it looks at the whole disk. What a power cut has left
  half moved is in one of the two places then. If anything was damaged, you are
  told first of all what, by name. What has lost its name is in the folder
  `Found` then, under a number.

Work that takes longer than a second shows how far it is, and *Stop* or Esc ends
it. What has been done by then stays done, except for a file or a folder that is
only half copied. Other windows with files and texts wait meanwhile. The
Terminal, the clock and programs in BASIC go on.

A folder can't be moved while the command line or a program works in it. The
dialog says so.

If OctoOS itself makes a mistake that it can't go on from, a text screen with
numbers says so. What was saved is on the disk, and a key starts it again. A
picture of that screen in [the
issues](https://github.com/Corricke/psychic-octo-journey/issues) helps to repair
it.

## Notes

Notes is for writing. Choose it in the first menu, or double-click on a text.
Lines are broken between words where the window ends.

The arrows, Home, End, Page Up and Page Down move. Ctrl-Home and Ctrl-End go to
the beginning and the end of the text. With Shift, all of these select. With the
mouse, drag over the text, also out of the window for more; double-click for a
word, or click with Shift. *Undo* goes back word by word, up to 1000 steps, also
past a *Save*.

### Saving

*Save* asks for a name if there is none yet, and *Save As* always does. A new
window is called "New Note" until then, the next one "New Note 2". A name
without an ending gets `.txt`. If it should have none, rename the file
afterwards.

The question also shows the folder in which the file goes. Click on that, or
press the arrow down, and a list has the disk, the folders around this one and
in it, and those with an open window. OctoOS begins with the folder whose window
is nearest to the front. You can type a path as well, such as
`/letters/ada.txt`, if there is a folder `letters`: [make
one](#files-and-the-trash) first, with *New Folder* in the window of the disk.

Closing the window, *Text Screen*, *Restart* and *Shut Down* ask what to do with
changes. After *Cancel*, all windows are still open. `shutdown` at the command
line has to be typed once more then.

If a file can't be saved, the text stays in its window. If a program or the
command line has changed the file since you opened it, Notes asks before it
replaces that.

All of this is the same in Paint, Sheet and BASIC, except for the ending.

### Finding a word

*Edit → Find* (Ctrl-F) asks for a word, or several, and selects the next place
where they are. After the last one, it begins at the top again. *Find Next*
(Ctrl-K) goes on. Small and capital letters are the same, and it doesn't matter
whether there is a space or a new line between two words. In Web and Sheet it
works in the same way, with the same word.

### How large a text can be

A text can have up to 1 MB. All texts, pictures, sheets and programs that are
open share less than 4 MB, however much memory the computer has. What is in a
file stays as it was, also what Notes can't show. A file with bytes that are 0
isn't a text.

## Paint

![Paint, with its tools at the left, the patterns below, and a part of a picture, 8 times as large](pictures/paint.png)

Paint is for drawing in black and white. Choose it in the first menu for an
empty picture of 384 x 256 dots, or double-click on a `.bmp` file. Choose a tool
at the left, the width of its line below the tools, and a pattern in the row at
the bottom. Then draw with the button held down. These are the tools, from the
top, row by row:

| Tool | |
|---|---|
| Select | drag a frame around something, and then drag what is in it to another place. With Ctrl or Alt it stays there, too, and a copy moves (without a mouse, only with Alt). The arrows move it dot by dot, Backspace deletes it, and Esc or a click elsewhere puts it down |
| Hand | moves the picture in its window, if there is more of it than can be seen |
| Pencil | thin and black, but white if it begins on something black |
| Brush | round, in the pattern |
| Spray | dots in the pattern, more and more of them while the button is down |
| Eraser | white. Below the tools are its sizes |
| Line | black |
| Fill | click into an area, and all of it gets the pattern |
| Text | click, and type. Below the tools are two fonts. Enter begins a new line, and a click elsewhere ends it |
| Zoom | click on a place to see it 8 times as large, and go on drawing there with all tools. Click on the tool to go back |
| Rectangle, Oval | only the line, or beside it filled with the pattern |

With Shift, lines are straight or have 45 degrees, rectangles become squares and
ovals circles, and Pencil, Brush and Eraser stay in one row or column.

*Undo* takes back one stroke after another, also past a *Save*. There is room
for hundreds of strokes, or for some twenty that change all of the picture.

*Cut* and *Copy* take what is selected. *Paste* puts it into the middle of the
window, selected, also in another picture. Pictures from Web and from the window
of a program in BASIC can be pasted, too, and a text when you have begun to type
one.

[Saving](#saving) works as in Notes, and the name gets `.bmp`, which other
computers know as well. Paint also opens such files from elsewhere, up to 1024 x
1024 dots, if they aren't compressed. Colours and greys become patterns of black
dots, and that is a new picture without a name, so the file stays as it is.
Paint can't change the size of a picture, or open other kinds, such as `.png`
and `.jpg`: [Web](#web) shows those.

## Sheet

![Sheet, with what a household gets and spends in each month, and the sums below](pictures/sheet.png)

Sheet is for numbers in cells: the costs of a household, a table of results, a
list. Choose it in the first menu, or double-click on `budget.sheet` in the
folder `examples` to see what it can do.

Click on a cell and type. Enter takes what you have typed and goes down, Tab
goes to the right, and after a row with Tabs, Enter goes to the beginning of the
next one. With Shift they go the other way. An arrow takes it, too, and goes
there. Esc leaves what was there before. To change something, click into the
line above, double-click on the cell, or press Enter on it.

| Typed | |
|---|---|
| `12`, `-3.5`, `3,5`, `1e3`, `12%` | a number. `3,5` is 3.5, but `1,250` is 1250, and `1,250,000` a million and more |
| `=B2*C2` | a formula |
| `'12` | a text, whatever follows the `'` |
| `Rent`, `007`, `1/2` | all else is a text, also what begins with 0 as a telephone number does |

Drag to select several cells, or use the arrows or a click with Shift. A click
on a letter or a number selects a whole column or row, and one on the corner all
that is used. If there are numbers in what is selected, the line above says
their sum and average. Backspace or Delete empties it. Home and End go to the
first and the last cell of the row, and with Ctrl of the sheet. There are 256
columns (A to IV) and 9999 rows, as far as the memory goes.

### Formulas

A formula begins with `=`. It can have numbers, cells (`B2`), ranges of cells
(`B2:B9`, only for functions), texts in quotes, `+ - * / ^ %`, `&` to join
texts, comparisons (`=`, `<>`, `<`, `<=`, `>`, `>=`) and brackets. What is
calculated first is as in other spreadsheets, also where that is odd: `=-2^2` is
4.

While you type one, click on a cell or drag over several to put in its name, or
go there with the arrows. Brackets that are still open at the end close
themselves.

| Function | |
|---|---|
| `SUM`, `AVERAGE`, `MIN`, `MAX` | of any cells, ranges and values: `=SUM(B2:B9,C4)` |
| `COUNT`, `PRODUCT` | how many numbers there are; all of them multiplied |
| `ROUND(x,2)`, `INT`, `ABS` | with two digits behind the point; the next lower whole number; without its sign |
| `SQRT`, `MOD(x,y)` | the square root; the remainder of a division |
| `EXP`, `LN`, `LOG10`, `PI()` | the natural logarithm is `LN` |
| `SIN`, `COS`, `TAN` | angles are in radians |
| `IF(B2>10,"much","little")` | one or the other, and with `AND`, `OR` and `NOT` for more than one condition. `TRUE` and `FALSE` are values, too |

`;` between the values is fine as well, and then `3,5` is 3.5 there, too. An
empty cell is 0, and texts in a range don't count.

When a formula is filled, copied or sorted to another place, the cells in it
move along, but not what has a `$`: `$B$4` stays, and `B$4` only moves sideways.
When you insert or delete rows and columns, or cut cells and paste them
elsewhere, formulas follow.

What goes wrong is shown in the cell, and in all cells that use it: `#DIV/0!`,
`#VALUE!` (no number), `#REF!` (a cell that is gone), `#NUM!` (no result),
`#LOOP!` (a cell that needs itself) and `#NAME?` (from a file: nobody knows this
name). Click on the cell, and the line above says it in words.

### The menu Cells

*Insert Rows*, *Insert Columns*, *Delete Rows* and *Delete Columns* take as many
as are selected. *Fill Down* (Ctrl-D) copies the first row of what is selected
into the others, and *Fill Right* (Ctrl-R) the first column. If it is only one,
they copy the one before it.

*Sort Upwards* and *Sort Downwards* order rows by the column of the current
cell: first numbers, then texts, then empty ones. With one cell selected, these
are all rows around it, up to an empty one. A heading at the top stays there, if
it is bold or has no numbers, and so does a last row in bold, for a sum. If you
select rows in one column, all that is in them moves along; in several columns,
only what is selected.

*As Typed*, *1234*, *1234.50* and *12%* are how numbers look. The cell keeps all
digits. In a cell that looks like *12%*, a 5 that you type is 5%. *Bold*
(Ctrl-B) is for texts, too. If you select a whole column or row, what is typed
there later looks the same.

Drag the line between two letters to change how wide a column is, and
double-click on it to make it fit. If a number doesn't fit, it loses digits
behind the point, and if that isn't enough, the cell is full of `#`.

### Moving and copying cells

What you *Cut* stays where it is, with dashes around it, until you *Paste* it:
then it moves there, and formulas that use it follow. *Copy* also puts the cells
on the clipboard as a text with tabs, for Notes. The other way round, lines with
tabs from Notes or a page become cells. *Find* looks at formulas and at what the
cells show. A large sheet is calculated while you go on working, and the line
above says so until that is done.

### Files of Sheet

[Saving](#saving) works as in Notes, and the name gets `.sheet`. Such a file is
a text, which a person or a program can write, too:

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

The first line has the version. Then there is a line for each column, each row
and each cell that has something in it or looks different. Columns and rows come
first. Before the colon there can be `width` (of a column, in dots), `1234`,
`1234.50`, `12%`, `bold` and `plain`; behind it is what somebody would type.

Sheet also opens tables from other programs, `.csv`, with commas, semicolons or
tabs between the cells. If the separator is a semicolon, a comma is usually the
point. *Save* keeps such a file as it was made: with what the cells show, but
without formulas and looks, so it asks first if that loses something. Any sheet
can be saved in this way, under a name that ends in `.csv`. If a file is too
large, or has lines that make no sense, what can be read opens without a name,
so that nobody saves it over the whole one.

A program in [BASIC](#basic) can write tables for Sheet:

```
OPEN "prices.csv" FOR OUTPUT AS #1
FOR i = 1 TO 10: WRITE #1, "thing " + STR$(i), i * 1.5: NEXT i
CLOSE #1
```

## Web

![Web, with a page about a harbour that has a picture, a table and a link](pictures/web.png)

Web shows simple pages: text with headings, links, pictures, lists, tables and
small forms. They come from the network or from the disk. It begins with its
start page, which has a few sites to try.

It isn't a browser for today's web. It gets pages from most sites, but many of
them have little to show here, as these things are missing:

- Scripts, styles, sounds, and all that moves. A site that is made by scripts is
  empty here, and its page says so.
- Signing in, and sending messages. There are no cookies, and of forms only
  those that ask for something, such as a search.
- The newest kinds of pictures (WebP, AVIF, SVG). In their place is the text
  that describes them.

What works well is old and small sites, sites that are mostly text, and whatever
you write yourself.

### Getting around

The buttons at the top lead back, forward and to the start page, and the last
one loads the page again, or stops one that is coming. Beside them is the
address: click on it, type another one and press Enter. `example.com` is enough.
What begins with a slash, such as `/web/page.html`, is a file on the disk. While
the mouse is over a link, its address is shown there.

| To | |
|---|---|
| scroll | the arrows, Page Up and Page Down, Home, End, or the space bar (with Shift: up) |
| go back | the first button, or Backspace, for up to 30 pages |
| fill in a form | click into a field, or press Tab to get from one to the next. Enter in a field sends the form |
| choose from a list | click on it. With keys: Tab, the space bar, the arrows, Enter |
| stop | the last button, or Esc |
| copy | drag over the text, or double-click on a word, and then *Copy*. If a picture is all that is selected, it is copied for [Paint](#paint) |
| see a picture alone | double-click on it |
| find a word | *Edit → Find* (Ctrl-F), and Ctrl-K for the next place |
| save | *File → Save As*. It also saves a picture that is shown alone. For paper there is [Save as PDF](#save-as-pdf) |
| open another window | *File → New Web Window* |

A page is shown when its text is there. The pictures come after that, those in
the window first. Web knows GIF (the first one if it moves), PNG, JPEG and BMP,
all in black and white: grey becomes a pattern of dots, and what is wider than
the window gets smaller. If a page can't be loaded, another page says why, and
you can correct the address.

What isn't a page, such as a `.zip` file, can be saved in the folder
`Downloads`. If that is stopped or the connection breaks, nothing of it stays.

### Pages that you want to keep

*File → Keep This Page* (Ctrl-S) adds a link to the start page, and the menu
*Go* has all links that are in that list. To take one out, go to that page,
choose *Keep This Page* once more, and then *Take It Off*. The start page is a
file like others, `/web/start.html`: with *File → Edit* you can give the links
other names or another order, or write some yourself.

### History

*Go → History* shows the pages from the network that you have seen, by day, the
newest first. They are in the file `/web/history`, a text with the time, the
address and the title of each. Words that you have searched for are in there as
well, as they are a part of the address. *Clear History* on that page deletes
it. When it has 64 KB, the older half goes.

### Your own pages

A page is a text in a simple language, HTML, and
[`/web/page.html`](web/page.html) tells how to write one. *File → Edit* (Ctrl-G)
shows the text of a page from the disk in Notes, and *File → Show* in Notes
leads back. In Web, open your page by its path, such as `/web/cats.html`.
Pictures can come from Paint. While [Share](#share) is open, the browser on your
computer can show your pages, too.

Web knows headings, paragraphs, lists, tables, quotes, bold letters, lines,
links, also to places in a page, pictures, forms, and text that stays as it is
(`pre`). Marks that it doesn't know do no harm.

### Who is this site?

With `https`, all that goes over the wire is encrypted, and the site has to
prove who it is. A small lock in front of the address says that the page has
come in this way. It says nothing about what is in the page, only that it is
from this address, and that nobody has read or changed it on the way. What
counts in an address is how the name of the site ends: whoever has `example.com`
can put anything in front of that. An arrow in the place of the lock means that
the address is that of a link under the mouse, or of a page that is still
coming.

To prove who it is, a site shows a certificate, in which somebody whom OctoOS
knows vouches for its name, until a certain day. If that isn't as it should be,
Web says why, and shows nothing from there: somebody could be in between. The
day comes from the clock, so if that is wrong, sites seem to have no valid
certificate. Look at [Settings](#settings) then. Some small sites forget to send
a part of what proves who they are. Other browsers find that elsewhere, and
OctoOS doesn't, so such a site can't be had here with `https`.

Without `http` or `https` in an address, Web asks with `http`, as many old sites
have nothing else. Most others send it on to `https`. If a site doesn't answer
in one of the two ways, the page about that has the other one as a link. What
comes with `http` can be read by everybody on the way.

Before you rely on the lock, read [what OctoOS doesn't protect you
from](#what-octoos-doesnt-protect-you-from).

### Limits of Web

Of a page, Web reads 1 MB at most, on a computer with 4 MB of memory about 500
KB. A picture can't be larger than a file of 2 MB. Some sites send their pages
compressed, although OctoOS says that it can't read that. Then a page says so.

## Calculator, Clock, Puzzle

**Calculator** is like one on a desk: every key works at once, so 2 + 3 × 4 is
20. You can use the keyboard as well. *Copy* takes the number, and *Paste* gets
one. The comma key types the decimal point, too.

**Clock** has hands, and shows the date. *Copy* takes the date as a text, for a
letter. The time is also at the right end of the menu bar. If it is wrong, see
[Settings](#settings).

**Puzzle**: put the numbers in order, with clicks or with the arrows. All tiles
between the one that you click on and the gap move together.

More games: [bricks.bas](#the-examples) is in the folder `examples`, and [Snake
and Blocks](#games) are in `bin`.

## Share

With Share, files get out of OctoOS and into it while it runs.

1. Choose *Share* in the first menu. A small window opens.
2. Open the address in that window in the browser on your computer. Usually it
   is http://localhost:8080/files/.
3. The page there shows what is on the disk, except for `bin` and the trash.
   *Save* beside a name gets that file onto your computer, and a click on the
   name shows it.
4. To bring files into OctoOS, choose *Put files into OctoOS*, or drop them
   anywhere on the page. They go into the folder `Downloads`.

It works as long as the window is open. The window says what was taken or has
come last.

- New files never replace others: the second `photo.jpg` becomes `photo 2.jpg`.
  Nothing else on the disk can be changed in this way.
- A file comes as a whole or not at all. Folders can't be put there, only the
  files in them.
- Letters in names that OctoOS doesn't have become `_`.
- There is no password: see [what OctoOS doesn't protect you
  from](#what-octoos-doesnt-protect-you-from).

If the window says that its port couldn't be used, another program on your
computer had that when OctoOS was started, perhaps a second OctoOS. [Starting
OctoOS](#starting-octoos) says how to take another one.

Programs on your computer can use the same address, such as `curl`:

```sh
curl -T a.txt http://localhost:8080/files/
curl -O http://localhost:8080/files/letters/ada.txt
```

At the command line, `serve` does the same without a window. Files can also get
out and in while OctoOS is switched off: see [Your
disk](#your-disk-backups-and-newer-versions).

## Save as PDF

*File → Save as PDF* (Ctrl-P) makes a file of what the window shows, for other
computers, where it can be read, printed and sent to somebody. It works in
Notes, BASIC, Paint, Sheet and Web. With [Share](#share) the file gets onto your
computer. OctoOS itself can't show it.

On paper it looks as it does on the screen, with the same letters. They are
sharp at any size, and one can search the text and copy from it. The pages fit
on A4 and on US Letter.

| What | On paper |
|---|---|
| a text | its lines are as long as the paper is wide, whatever the window is |
| a program | has its own letters, 80 in a line |
| a picture | is in the middle, and smaller if it doesn't fit |
| a sheet | has lines around its cells. If it is too wide, the other columns follow on more pages |
| a page from Web | has the same lines as in its window, and all pictures. Links can be clicked |

The PDF is only a copy: what is in the window counts as saved or not as before.

## Settings

*System → Settings* has five things. Each works as soon as you click on it, and
is kept for the next start.

- **Background**: what is behind the windows.
- **Keyboard**: the layout. At first it is the American one. AltGr and dead keys
  work: ´ and then e make é, and with the space bar it is ´ itself.
- **Sound**: without it, no program can be heard. If you never hear one, see
  [Starting OctoOS](#starting-octoos).
- **Start with the windows**: the computer goes straight to the desktop. Any key
  in the second before the windows come keeps the text screen.
- **Clock**: the two arrows put the time forward or back by half an hour. Mostly
  you don't need them: at each start, OctoOS gets the time of your computer,
  summer time included. Only [in a browser](#in-a-browser) it is UTC, until you
  say where you are.

All this is in a text file on the disk, `settings`, which you can also write
yourself:

```
keyboard de
sound off
windows yes
background 14
clock +2:00
view list
```

The names of keyboards are `us`, `us-intl`, `uk`, `de`, `ch`, `fr`, `es` and
`it`. The backgrounds are 0 (white), 5, 4, 3, 2 (greys, from light to dark), 1
(black), 8 (lines), 13 (bricks), 14 (waves) and 15 (scales). `clock` is how far
the clock of the computer is off, from -23:30 to +23:30. `view` is how new
windows for files look: `icons`, `list` or `date`. That is the last choice in
their menu *View*.

The file is read when OctoOS starts. A line that makes no sense isn't used. The
text screen says so, unless its first word is wrong or `view`. If the file can't
be written, because the disk is full for example, a dialog says so, and what you
choose lasts only until OctoOS is switched off.

## BASIC

![A game in BASIC, with a ball, a paddle and rows of bricks, in front of the text of its program](pictures/basic.png)

BASIC is a language for programs of your own, in the style of the 1980s. Old
listings with line numbers and `GOTO` mostly run, and new ones do without these.
This chapter begins with a first program, and then has all words of the
language. You can read it beside your program.

### A first program

Choose *BASIC* in the first menu. An empty window opens. Type this:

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
- `i`, `x`, `y` and `r` are *variables*: names for numbers. `x = 5` lets `x` be
  5 from then on, until it gets another value.
- `RND(384)` is a random number from 1 to 384. The picture is 384 dots wide and
  256 high, and `x` and `y` count them from its upper left corner, to the right
  and down.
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

### The examples

The folder [examples](examples/) has more programs, to be read, changed and run:

| | |
|---|---|
| `guess.bas` | find out a number: `PRINT` and `INPUT` |
| `curves.bas` | what a pen in a rolling wheel draws |
| `mirror.bas` | draw with the mouse, and see it eight times |
| `tune.bas` | plays music and writes down the notes |
| `bricks.bas` | a game with a ball, for the mouse. It keeps the best result |
| `shopping.bas` | a list that is still there the next time |
| `life.bas` | a world of cells that live, die and are born |

### Writing and running

A program is a text whose name ends in `.bas`. You write it as in
[Notes](#notes), and [save](#saving) it in the same way. A new line begins with
as many spaces as the one before.

*Run* takes the text as it is in the window, saved or not. If something in it is
wrong, a dialog says what, and the line is selected. What goes wrong while it
runs is written into its picture. In the window of the program, the menu has
*Stop* in the place of *Run*. When it is over, the title says "ended", and *Run*
begins again. Closing the window stops the program without a question, and so do
*Text Screen*, *Restart* and *Shut Down*. Several programs can run at the same
time, and you can do something else meanwhile.

The picture has 384 x 256 dots, unless the program wants another size. `PRINT`
writes 25 lines of 63 letters, and then all of the picture moves up. What has
been drawn is seen at the next `PAUSE` or `INPUT`, or after a tenth of a second.
So a game can draw everything again and again without flicker, with a
`PAUSE 0.02` after each picture. Keys go to the program while its window is in
front, except for those of the menus. A game is smoother with the mouse than
with a key that is held down. *Copy* puts the picture on the clipboard, for
[Paint](#paint).

### The language

Capital and small letters are the same, except in texts. Spaces separate words:
`FOR i`, not `FORi`. `:` stands between statements in one line. A line can begin
with a number, or with a label such as `again:`, which `GOTO` and others can
name.

A name of a variable has letters from a to z, digits and `_`. If it ends in `$`,
it is that of a text; all others are numbers: `name$ = "Ada"`, `points = 7`. A
variable is 0 or empty until it gets a value, and belongs to the whole program.
Words of the language such as `PI` or `width` can be names, too. Numbers have
about 15 digits, of which `PRINT` shows 9, or all of a whole number.

| Values and texts | |
|---|---|
| `a = 1`, `LET a$ = "x"` | give a value to a variable. A `"` in a text is written twice |
| `DIM a(10)`, `DIM b$(3, 4)` | an array of numbers or texts, for the indexes from 0 to that, one to three of them. A second `DIM` empties it |
| `SWAP a, b` | exchange two values |
| `DATA 1, two, "a, b"` | values in the program |
| `READ a, b$, c$` | takes them, one after another |
| `RESTORE`, `RESTORE more` | read them again from the first one, or from that label |
| `RANDOMIZE 5` | `RND` gives the same numbers in every run. Otherwise, or without a number, they are always others |
| `' text`, `REM text` | a comment |

| Asking and showing | |
|---|---|
| `PRINT a; b$, c` | show values, also as `?`. `;` leaves no space between them, and `,` goes to the next column of 16. At the end, both stay in the line. `TAB(n)` goes on in column n |
| `INPUT a` | ask for a value. `INPUT "Your name? "; n$, x` asks for several, with commas between them. If the question doesn't end with a space, a `?` follows, but not with a `,` behind it |
| `LINE INPUT "Text? "; a$` | ask for a whole line, with commas and all |
| `CLS` | clear the screen |
| `LOCATE row, column` | go to a place, from 1, 1 on |
| `PAUSE 0.5` | wait so many seconds |

| What is done when | |
|---|---|
| `IF a = 1 THEN` | what follows in the same line is done if that is so, and what is behind `ELSE` if not: `IF a = 1 THEN PRINT "one" ELSE PRINT "more"`. `THEN 100` goes to the line with that number |
| `IF`, `ELSEIF`, `ELSE`, `END IF` | the same in several lines: then nothing is behind `THEN`. `ENDIF` is the same as `END IF` |
| `FOR i = 1 TO 10 STEP 2` | count, up to its `NEXT i`. Without `STEP` by 1 |
| `WHILE a < 5` | as long as that is so, up to its `WEND` |
| `DO`, `LOOP` | again and again. One of the two can have `WHILE` or `UNTIL` and a condition behind it |
| `EXIT FOR` | leave the innermost one. So do `EXIT WHILE`, `EXIT DO`, `EXIT SUB` and `EXIT FUNCTION` |
| `GOTO 100`, `GOTO again` | go on somewhere else. `GO TO` is the same |
| `GOSUB 100` | the same, and `RETURN` comes back |
| `ON n GOTO 100, 200` | to the first of them if n is 1, and so on. So does `ON n GOSUB a, b` |
| `END`, `STOP` | end the program |

An `IF` in several lines looks like this:

```
' How large?
INPUT "A number? "; a
IF a > 100 THEN
  PRINT "That is a lot."
ELSEIF a > 10 THEN
  PRINT "That is some."
ELSE
  PRINT "That is little."
END IF
```

| Parts of your own | |
|---|---|
| `SUB draw(a, b$)` | a statement of your own, up to its `END SUB`. It is used as `draw 1, "x"` or `CALL draw(1, "x")` |
| `FUNCTION twice(a)` | a function of your own, up to its `END FUNCTION`. `RETURN a * 2` says what it gives. It is used as `twice(5)`. If it gives a text, its name ends in `$` |
| `LOCAL i, t$` | variables that belong only to this `SUB` or `FUNCTION`, as its parameters do |

| Sound | |
|---|---|
| `SOUND 440, 0.5` | a tone of 440 Hz for half a second, and the program waits for its end. Without the time, both go on, the tone until `SOUND 0` |
| `BEEP` | a short tone |
| `PLAY "T120 O4 L4 C D# E- A2"` | a tune: notes with `#` or `-`, and a length: 2 is a half note, and a dot makes it longer. `L` is the length for notes without one, `T` the tempo, `O` the octave from 1 to 8, `<` and `>` go down and up, `P` or `R` is a rest |

### Calculating

From the strongest to the weakest, the signs are `^`, the sign `-`, `*` and `/`,
`\` (a division without the part behind the point), `MOD` (what is left by it),
`+` and `-`, then `=` `<>` `<` `>` `<=` `>=`, which give `TRUE`, that is -1, or
`FALSE`, that is 0, then `NOT`, `AND`, `OR` and `XOR`: `a > 1 AND a < 5`.

`+` also joins texts, but not a text and a number: that needs `STR$`, as in
`"Points: " + STR$(points)`.

Behind `IF` and the like, everything but 0 is true: `IF MOUSEB THEN` asks
whether the button is down, and `IF MOUSEB = 0 THEN` whether it is up. `NOT`,
`AND`, `OR` and `XOR` are for comparisons, as in `IF NOT a = 1 THEN`. With other
numbers they work on the bits: `6 AND 3` is 2, and `NOT 1` is -2, which is true.

| Numbers | |
|---|---|
| `ABS(x)`, `SGN(x)` | without its sign; only that, as -1, 0 or 1 |
| `INT(x)`, `FIX(x)` | the next lower whole number; the next one towards 0 |
| `ROUND(x, 2)`, `ROUND(x)` | the nearest with two digits behind the point, or with none |
| `MIN(a, b)`, `MAX(a, b)` | the smallest and the largest one, also of more than two |
| `SQR(x)`, `EXP(x)`, `LOG(x)` | square root, e to the power of x, logarithm to the base e |
| `SIN(x)`, `COS(x)`, `TAN(x)` | angles are in radians |
| `ATN(x)`, `ATN2(y, x)`, `PI` | the angle with this tangent; that of the point (x, y); 3.14159 |
| `RND`, `RND(6)` | a random number from 0 up to 1; a whole one from 1 to 6. `RND(1)` is the same as `RND`, for old listings |
| `TIMER` | seconds since the start of the computer |

| Texts | |
|---|---|
| `LEN(a$)` | how many letters |
| `LEFT$(a$, 2)`, `RIGHT$(a$, 2)` | the first two; the last two |
| `MID$(a$, 3, 2)` | two from the third one on; without the last 2, all from there on |
| `INSTR(a$, b$)` | where in `a$` is `b$`? 0 if it isn't there. `INSTR(5, a$, b$)` begins to look at the fifth letter |
| `UPPER$(a$)`, `LOWER$(a$)` | in capital or small letters |
| `STRING$(5, "ab")`, `SPACE$(5)` | the same text or a space, five times |
| `STR$(x)`, `VAL(a$)` | a number as a text, and the other way round |
| `CHR$(65)`, `ASC(a$)` | the letter with this number, here an A; the number of the first letter |
| `TIME$`, `DATE$` | such as `14:05:09` and `2026-12-30` |
| `INKEY$` | the key that was pressed, or an empty text. It doesn't wait. Keys without a letter are `UP`, `DOWN`, `LEFT`, `RIGHT`, `ENTER`, `ESC`, `TAB`, `BACKSPACE`, `DELETE`, `HOME`, `END`, `PAGEUP` and `PAGEDOWN` |

### Drawing and the mouse

These words only work in a window. The dot (0, 0) is at the top left, and what
lies outside of the picture isn't seen.

| | |
|---|---|
| `WINDOW 480, 300` | an empty picture of another size, from 64 x 64 to that |
| `WIDTH`, `HEIGHT` | its size |
| `COLOR n` | how all is drawn from now on: 0 is white, 1 black, and 2 to 15 are the patterns of Paint. Letters and the dots of a `PICTURE` are white or black |
| `PEN n` | how wide lines are, from 1 to 16 dots |
| `PLOT x, y` | a dot |
| `LINE x1, y1, x2, y2` | a line |
| `BOX x, y, w, h` | a rectangle, `w` dots wide and `h` high. `FILLBOX` fills it |
| `CIRCLE x, y, r` | a circle around that dot. `FILLCIRCLE` fills it |
| `OVAL x, y, w, h` | what fits into that rectangle. `FILLOVAL` fills it |
| `PAINT x, y` | fill all around that dot that has its colour |
| `TEXT x, y, a$` | letters at any place. `TEXT x, y, a$, 1` has large ones. It knows some letters that `PRINT` doesn't, such as € |
| `PICTURE "tree.bmp", x, y` | a picture from Paint, with its upper left corner there. It comes from the folder of the program, or has a whole path. Only what is black in it is drawn |
| `POINT(x, y)` | 1 if that dot is black, 0 if not |
| `MOUSEX`, `MOUSEY` | where the mouse is in the picture |
| `MOUSEB` | 1 if its button is down in there, or was pressed since the last time |

An earlier click counts for `MOUSEB` as well.
`DO: PAUSE 0.02: LOOP WHILE MOUSEB` lets go of it, before a program waits for a
new one.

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

If the wall shouldn't be seen through the man, draw his shape, all in black, as
another picture. Show that one first, after `COLOR 0`, and then the man after
`COLOR 1`.

### Saving something

What a program should remember when it runs again, such as the best result of a
game, goes into a file. This one counts how often it has been started:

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
| `OPEN ... FOR OUTPUT AS #1` | to write a new file. If there is one of that name, the new one takes its place |
| `OPEN ... FOR APPEND AS #1` | to write more at its end, or a new one if there is none |
| `CLOSE #1`, `CLOSE` | what was written is saved now, and the number is free again. Without a number, that is so for all that are open |
| `PRINT #1, "Points: "; a` | as `PRINT`, but into the file: lines for people |
| `WRITE #1, a, b$` | values for `INPUT #`, which gets back exactly the same |
| `INPUT #1, a, b$` | the next values. Each ends with its line or at a comma, and a text can be in quotes |
| `LINE INPUT #1, a$` | the next line, with all that is in it |
| `EOF(1)` | `TRUE` if there is no more to read: `DO UNTIL EOF(1)`. An empty line counts as more |
| `KILL "a.txt"` | delete it |

A name is that of a file in the folder of the program, or a whole path, such as
`/notes/a.txt`. As long as the program isn't saved itself, its folder is `/`.
What is written is only in memory until `CLOSE`, or until the program comes to
its end, which saves all that is still open. *Stop*, closing the window and the
end by a mistake don't: they leave the old file as it was. No program in BASIC
can change what is in `/bin`, or `/startup`. All other files are open to it.

### When something goes wrong

A mistake is told with its line, counted from the top of the text:
`Line 12: there is no FOR for this NEXT.` In an old program, the line's own
number follows in brackets. Many are found before the program begins. One that
shows only while it runs is its end, unless it handles that itself. This program
shows a file, and if there is no such file, it asks again:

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
| `RESUME`, `RESUME NEXT` | the end of a handler: try the same statement once more; go on with the next one |
| `RESUME again` | the end of a handler: go on at that label |
| `ERR`, `ERL`, `ERROR$` | the last mistake: its number, its line and what was wrong |
| `ERROR 200` | make a mistake with this number, from 1 to 255 |

If the mistake is in the first line of a loop or an `IF`, the next statement is
the one behind all of it. In a `SUB` or `FUNCTION`, `ON ERROR` holds until its
end; without one there, that of the caller does. Another mistake inside a
handler ends the program.

If `CLOSE` can't save a file, because the disk is full, it stays open, and
nothing is lost: `RESUME` or another `CLOSE` tries again, and `KILL` can make
room before. If a file can't be saved at the end of a program, you are told in
any case.

The numbers are those of old BASICs, as far as they had one:

| Number | |
|---|---|
| 3 | `RETURN` without a `GOSUB` |
| 4 | no more `DATA` |
| 5 | a value that isn't possible there |
| 6 | a number is too big |
| 7 | not enough memory |
| 9 | outside of the array |
| 11 | a division by 0 |
| 13 | a text where a number is needed |
| 15 | a text is too long |
| 20 | `RESUME` without a mistake |
| 28 | too many calls inside of each other |
| 52 | no open file has this number |
| 53 | no such file |
| 54 | the file is open for something else |
| 55 | the file is open already |
| 61 | the disk is full |
| 62 | no more to read |
| 64 | no file can have this name |
| 70 | this can't be changed |
| 71 | the disk can't be read or written |
| 76 | no such folder |

### Limits of BASIC

A text can have up to 32767 bytes (a letter such as é takes two), a name 40
letters, and what is typed at an `INPUT` 250. Calls of `SUB` and `FUNCTION` can
go 10000 deep. In a window, a program can use 1 MB: an array of 100,000 numbers
fits, and a file of about 500 KB. Where a whole number is needed, as for an
index, it is rounded down. `GET #` and `PUT #`, `PEEK` and `POKE`, `DEF FN` and
variables such as `n%` are not there.

### BASIC at the command line

`basic /examples/guess.bas` runs a program with text only. The names of files
lead there from the current folder. What is printed can go into a file or a
pipe, and `INPUT` and `INKEY$` can read from one. Ctrl-C ends a program.

## The command line

OctoOS can also be used with typed commands. They work in the window *Terminal*
in the first menu, and on the text screen: *System → Text Screen*, or any key in
the second before the windows come.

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
octo:/> ls docs | wc
3 lines, 7 words, 38 bytes
octo:/> ls docs > files.txt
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

`octo:/>` is the prompt, and `/` in it the folder in which you are. What you
type after it is a command, or the name of a program in `/bin`, or a path such
as `docs/mine.elf`.

### Commands

| Command | |
|---|---|
| `help` | list all commands. `help ls` shows only the line about `ls` |
| `ls [-l] [path]` | list a folder; with `-l` also when each file was changed |
| `cd [dir]` | go to another folder; without a name to `/` |
| `cat <file>` | print a file |
| `write <file> <text>` | write the rest of the line to a file, with all signs that are in it |
| `mkdir <dir>` | make a folder |
| `mv <from> <to>` | rename a file or folder, or move it into the folder `<to>`. A file of that name is replaced |
| `rm <path>` | remove a file or an empty folder. There is no trash here |
| `run <file> [args]` | run a program even if a command has the same name |
| `do <file>` | run a [script](#scripts) |
| `ps` | list what is running |
| `kill <pid>` | stop a program; `ps` shows its number. What it hasn't saved is lost, and for `desktop` that is all that isn't saved in the windows |
| `fg [pid]` | bring a program from the background to the front, where it gets what you type |
| `keys [layout]` | show or change the keyboard, until OctoOS is switched off: `keys de`. [Settings](#settings) keeps it |
| `date`, `uptime` | date and time; time since the start |
| `echo <text>` | print text |
| `clear` | clear the screen |
| `color <fg> <bg>` | the colours of the text, from 0 to 15 |
| `history` | the last lines that were typed |
| `desktop` | start the windows, or go back to them |
| `shutdown`, `reboot` | switch off; start again. If something in the windows isn't saved, or a program runs there, they say so, and have to be typed once more |
| `about` | about OctoOS |
| `disk`, `mem`, `heap` | the disk and the memory of the computer, for the curious |
| `peek <hex> [len]` | what is in the memory at an address |

The name of a text isn't a command, but it leads to one: `letter.txt` says how
to read it, with `more "letter.txt"`, and how to run it if it is a script, with
`do "letter.txt"`.

### Programs

| Program | |
|---|---|
| `cp <from> <to>` | copy a file |
| `more [file]` | show a text, a screen at a time (space: on, Enter: one line, q: quit) |
| `edit <file>` | write a text, on the whole screen |
| `wc [file]` | count lines, words and bytes |
| `head [-n N] [file]` | the first lines |
| `sort [-r] [-n] [file]` | sort lines; `-r` the other way round, `-n` as numbers |
| `calc [expression]` | calculate: `calc 2*(3+4.5)^2` |
| `basic <file>` | run a program in [BASIC](#basic) |
| `snake`, `blocks` | two [games](#games) |
| `fetch <url> [file]` | get something from a web server, and print or save it |
| `serve [port]` | what [Share](#share) does, without a window |
| `ping <host> [-n N]` | how long does an answer take? In QEMU, perhaps only 10.0.2.2 answers, which is your own computer |
| `net` | the network card and the addresses |
| `sleep <seconds>` | wait |

And `grep [-i] [-v] [-n] [-c] <text> [file or folder]` shows the lines that
contain a text; put it in quotes if it has spaces. With `-i`, small and capital
letters are the same, `-v` shows all other lines, `-n` their numbers, and `-c`
only how many. In a folder, it looks into all texts there and below.

Where a file is optional, a program reads what comes to it instead: `ls | sort`.
A name with a wrong option, such as `sort -h`, shows how it is used.

### Putting commands together

| Typed | |
|---|---|
| `a \| b` | what `a` prints goes to `b`: up to 6 commands, and only the first can be one of the table [Commands](#commands) |
| `a < file` | `a` reads the file instead of the keyboard |
| `a > file` | what the last command prints goes into the file |
| `a >> file` | the same, at the end of the file |
| `"my file"`, `'a \| b'` | quotes keep spaces and signs as they are |
| `a &` | run a program in the background |
| `# text` | a comment, if the line begins with it |

A file gets what is written to it when the command ends. If the command failed
before it had written anything, or couldn't read all of its input, the file
stays as it was.

### Keys

| Key | |
|---|---|
| Tab | complete a name, with quotes if it needs them. If there are several, press it again to see them |
| ↑, ↓ | earlier lines |
| ←, →, Home, End | move in the line. Delete and Ctrl-U delete |
| Ctrl-C | stop the program, or forget the line |
| `Ctrl-\`, Ctrl-4 | stop a program that uses Ctrl-C itself |
| Ctrl-D | the end of what you type, for a program that reads it |
| Ctrl-L | show the prompt and the line again |

A line can have up to 255 letters, fewer if some have accents. It takes the
letters of the Latin, Greek, Cyrillic, Armenian and Georgian scripts. Others,
such as Chinese or Arabic ones and emoji, aren't possible here. The text screen
shows a `?` for letters that it has no picture of.

### The Terminal

The window shows the same as the text screen, black on white. Closing it stops
nothing: opened again, it shows what has happened since.

Every key goes to the program in the window, Ctrl-C and Ctrl-W too, so the menus
are only for the mouse there. Drag over the text to select it, or double-click
on a word or a path. *Copy* takes that, and *Paste* types what has been copied:
the command line runs each line that is complete.

A program that you open in a window of files runs here. If something else is
still running, a dialog says so instead. *Restart* and *Shut Down* ask first if
a program is running here, as they can't know what it hasn't saved.

### The editor

`edit letter.txt` shows a text on the whole screen, and its keys in the last
line: Ctrl-S saves, Ctrl-O saves under another name, Ctrl-Q quits, Ctrl-F finds
(Ctrl-G again), Ctrl-K cuts lines and Ctrl-U puts them back. Ctrl-Z undoes and
Ctrl-Y redoes, one action at a time. Ctrl-L draws the screen again. A text can
have up to 1 MB. What can't be shown is kept, and looks like a `?`.

### The calculator

Without an expression, `calc` calculates each line that you type, or that comes
from a file: `calc < sums.txt`. An empty line ends it, and `help` shows what it
knows: `+ - * / % ^`, functions such as `sqrt(2)`, `ln` and `log` (base 10),
angles in radians, `pi` and `e`, `ans` for the last result, names (`x = 3`), and
numbers such as `1e-3` and `0x1f`. Here, `-2^2` is -4.

### Games

`snake`: eat, and don't run into anything. `blocks`: fill rows with falling
pieces. Both are played with the arrows or W, A, S and D. P pauses, M switches
the sound off and on, and Q pressed twice quits.

```
snake [-l level] [-s number] [-t] [-q]
blocks [-l level] [-s number] [-t] [-q]
```

With `-l 5` a game begins at level 5 of 10, `-q` is without sound, and `-s 7`
gives the same game every time. With `-t` nothing moves without a key, for
thinking. The five best results are in `/snake.hi` and `/blocks.hi`, except for
games with `-t`. Remove the file to begin again.

### Files from the network

`fetch http://example.com/` prints a page, and with a name behind it, such as
`page.html`, it saves it. `fetch http://example.com/ | grep title` looks for
something in it. Addresses with `https://` work, too. Without either,
`example.com` is `http://example.com/`.

To get something from your own computer in this way, type
`python3 -m http.server --bind 127.0.0.1 8000` there, in a folder with files for
OctoOS. In OctoOS, your computer is 10.0.2.2:
`fetch http://10.0.2.2:8000/a.txt a.txt`.

`serve` prints a line for each visitor. Ctrl-C stops it, or `kill` with its
number if it was started with `serve &`.

### Scripts

`do <file>` runs the lines of a text as if they had been typed. Empty lines and
comments do nothing. A script can run others, up to 8 inside each other. There
are no variables, conditions or loops: for those there is [BASIC](#basic). `do`
itself can't be used with `|`, `>` or `&`, but the lines of the script can.

A line with a mistake ends the script, and the number of the line is shown: an
unknown command, for example, or a file that isn't there. So does Ctrl-C. A
command that was run and failed doesn't: `mkdir logs` may find that there is
one.

If there is a file `/startup`, it runs each time OctoOS starts, before the
windows. It says so, and waits for a second: any key then skips it, and the
windows as well. `edit /startup` writes it. (Notes would call it `startup.txt`.)

## Starting OctoOS

There are three ways. Each keeps what you save.

### With the finished disk

Get [QEMU](https://www.qemu.org/download/), which is a computer made of
software, and `octoos-1.0.zip` from [the
releases](https://github.com/Corricke/psychic-octo-journey/releases). Unpack it.
In a terminal, in the folder `octoos-1.0`:

```sh
cp -i octoos.img my-disk.img
qemu-system-i386 -drive format=raw,file=my-disk.img -rtc base=localtime -cpu qemu32,+rdrand -nic user,hostfwd=tcp:127.0.0.1:8080-:80
```

The first line makes a disk of your own, which keeps all that you save: it is
for the first time only. From then on, the second one starts OctoOS, in a small
window: QEMU's menu *View* makes it larger.

- On Windows, the first line is `copy octoos.img my-disk.img`, and the folder of
  QEMU, such as `C:\Program Files\qemu`, has to be in the Path.
- `-rtc base=localtime` gives OctoOS the time of your computer. Without it, the
  clock shows UTC.
- `-cpu qemu32,+rdrand` lets the random numbers of your computer reach OctoOS,
  for `https`.
- `-nic user,hostfwd=tcp:127.0.0.1:8080-:80` is the way for [Share](#share). If
  QEMU doesn't start and says "Could not set up host forwarding rule", another
  program has the port 8080: write another number there, such as 8090, and go to
  http://localhost:8090/files/ then. (Share itself goes on saying 8080, unless
  you type `write /bin/web-port 8090` at the command line.)
- There is no sound in this way. To hear something, add
  `-audiodev pa,id=a -machine pcspk-audiodev=a`. On some Linux systems it is
  `pipewire` or `alsa` in the place of `pa`, on a Mac `coreaudio`, and on
  Windows `dsound`.
- On some systems the program is called `qemu-system-x86_64`. That works as
  well.

### In a browser

This needs [Docker](https://docs.docker.com/get-docker/) and git:

```sh
git clone https://github.com/Corricke/psychic-octo-journey
cd psychic-octo-journey
docker compose up
```

Then http://localhost:8080/ is its screen. The first time takes a minute or a
few, for a download of less than 200 MB. After that it is there in seconds.

*Shut Down* in OctoOS ends it, and the same command starts it again. Ctrl-C in
the terminal, or `docker compose stop`, is like pulling the plug: what isn't
saved is lost. Closing the page stops nothing: open it again, and all is as it
was.

- Some keys belong to the browser, such as Ctrl-W, which closes the page. The
  menus have all that these do. With *Full screen* below the picture, Chrome and
  Edge leave them to OctoOS, and Esc has to be held down to get out again.
- Browsers keep the sound silent until you have clicked there or typed
  something.
- The button *Files* below the picture leads to the page of [Share](#share),
  once that window is open in OctoOS. Text can't be copied between OctoOS and
  your computer in any other way.
- The clock shows UTC, unless a file `.env` beside `compose.yaml` says where you
  are: `TZ=Europe/Berlin`. [Settings](#settings) can put it right as well, but
  knows nothing of summer time. The line `WEB_PORT=9000` in that file takes
  another port than 8080.
- 10.0.2.2 is the container here, and not your computer. A server on your
  computer is at 172.17.0.1 with Docker on Linux, if it is started with that
  address: `python3 -m http.server --bind 172.17.0.1 8000`. With Docker Desktop,
  your computer is called `host.docker.internal`.
- Only your own computer can reach the page. If OctoOS runs on a server, type
  `ssh -L 8080:localhost:8080 server` on your computer, and the page is at
  http://localhost:8080/ there, too.

### From the source

On Debian or Ubuntu:

```sh
sudo apt install git gcc make nasm dosfstools mtools qemu-system-x86
git clone https://github.com/Corricke/psychic-octo-journey
cd psychic-octo-journey
make run-vga
```

`make run-vga` builds OctoOS and opens QEMU's window. The terminal shows the
command line meanwhile, and you can type there as well. `make run` is the same
without a window: then there is only the command line. (If that is the first
start of a new disk, nobody sees the page that opens by itself then: it is
*Help* in the first menu.) How all this is made is in
[TECHNICAL.md](TECHNICAL.md).

- To end it, use *Shut Down* or `shutdown`. Closing the window, or Ctrl-] and
  then x in the terminal, is like pulling the plug.
- If another program has the port 8080, a line says so, and OctoOS starts
  without [Share](#share). `make run-vga WEB_PORT=9000` takes another one.
- In the window, each dot of OctoOS is 2 x 2 dots of the screen.
  `GDK_SCALE=1 make run-vga` makes it half as large.
- The editor, `more` and the games need a terminal of at least 80 x 24 letters.
- For sound, QEMU has to be told where to play it. What is right in the place of
  `pa` is [above](#with-the-finished-disk):

```sh
make run-vga QEMU="qemu-system-i386 -audiodev pa,id=a -machine pcspk-audiodev=a"
```

## Your disk, backups and newer versions

All that you save is in one file on your computer, the disk of OctoOS:

| Started with | The disk |
|---|---|
| the finished disk | `my-disk.img` |
| Docker | the volume `octoos_disk` |
| `make` | `disk.img` beside the source |

There is room for about 14 MB of your files. How to make [a larger
disk](TECHNICAL.md#a-larger-disk) is in TECHNICAL.md.

A copy of that file, made while OctoOS is switched off, is a backup of
everything. With Docker, this line makes one (on Windows, type it in WSL or
`cmd`, and not in PowerShell):

```sh
docker compose run --rm -T octoos cat disk.img > backup-1.img
```

Look whether it has 16 MB: if something went wrong, it is empty. Give each
backup a name of its own, as this line replaces what has that name already. The
next line puts a backup back, in the place of all that is on the disk. OctoOS
has to be switched off for that, too:

```sh
docker compose run --rm -T octoos sh -c "cat > disk.img" < backup-1.img
```

For a fresh start, delete the disk, or with Docker type
`docker compose down --volumes`. Only one OctoOS at a time can run from a disk.

While OctoOS runs, [Share](#share) gets files out and in. While it is switched
off, mtools can do that: `mcopy -i my-disk.img@@1M a.txt ::` puts a file onto
the disk, and `mcopy -i my-disk.img@@1M ::a.txt .` gets one from there.

### A newer OctoOS

Your files stay when OctoOS gets newer. Shut it down first.

- **With the finished disk**: unpack the new zip, put your `my-disk.img` into
  its folder, and type there `sh update.sh octoos.img my-disk.img`. From then
  on, start OctoOS there. This needs Linux, a Mac, or WSL on Windows, and the
  programs QEMU and `mtools` (`sudo apt install mtools`, or
  `brew install mtools`).
- **With Docker**: `git pull`, and then `docker compose up --build`.
- **From the source**: `git pull`, and then `make run-vga` as ever.

In all three cases the same happens to your disk. New are the system itself and
the programs in `/bin`, so don't keep programs of your own there under the same
names. In `/examples` and `/web` you get what is missing, and the newest version
of everything that you haven't changed. The guide is always the newest, so write
your remarks elsewhere. What no longer belongs to OctoOS goes, unless you have
changed it. All else stays, also your settings and the links on the start page
of Web.

`update.sh` says at the end that your disk has the new OctoOS, and that your
files are as they were. All of it is done to a copy beside your disk, which
takes its place then. So whatever happens, a power cut or Ctrl-C, you have
either your old disk or the finished new one. For a moment this takes about
twice the size of the disk. (If your computer itself goes off in that moment, a
folder with a name such as `my-disk.img.x7Qb2K` is left beside the disk. You can
delete that folder.)

If something is in the way, `update.sh` says what, and what you can do about it.
Then your disk is as it was, except in two cases:

- "There is no room for …": the new OctoOS is there, only that example or page
  isn't. It comes the next time, if there is room.
- "… is damaged": only the kernel is new. Start it once: OctoOS looks at the
  disk then, repairs what it can, and says what it can't. Shut it down and do
  this again. If it says the same once more, get your files out with
  [Share](#share), and begin with a new disk.

"… has been started already" means that the two names are the wrong way round,
or that you have started `octoos.img` itself: then unpack the zip again.

## What OctoOS doesn't protect you from

OctoOS is a small computer to play and to work with. Don't keep anything in it
that has to stay a secret, or that you have nowhere else.

- **No users, no passwords.** Whoever sits in front of it can do everything, and
  every program can read and change every file. So run only programs that you
  know.
- **Nothing secret through the network.** The encryption for `https` was written
  for OctoOS, and nobody from outside has checked it. It is there so that sites
  open. And what goes over `http` can be read by everybody on the way.
- **The list of those who vouch for sites** is as old as your OctoOS, and it
  isn't checked whether somebody has taken a certificate back.
- **The network of OctoOS is that of your computer.** Programs in OctoOS and
  pages in Web can send requests to your computer (10.0.2.2) and to others near
  it, even to what only answers your own computer.
- **Share and `serve` show all files** on the disk to everybody who can reach
  them, those in the trash, too, and take in new ones. In the three ways of
  starting above, that is only your own computer. In any other network, it is
  everybody there. Pages on the web can't get at your files through your
  browser.
- **The page of the container** has no password either. Whoever sees it can use
  OctoOS and its network. So it only answers your own computer: leave that as it
  is.
- **The history of Web** is a plain text, `/web/history`, which Share shows as
  well.
- **Your files are in one file** on your computer. Make a copy of it [now and
  then](#your-disk-backups-and-newer-versions).

If you find a hole, please write it into [the
issues](https://github.com/Corricke/psychic-octo-journey/issues).
