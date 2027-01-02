# Changing something in OctoOS

Mistakes and wishes go into [the
issues](https://github.com/Corricke/psychic-octo-journey/issues). For changes,
[TECHNICAL.md](TECHNICAL.md) says how OctoOS is made and what each file is for.
`make run-vga` builds and starts it.

- **A test belongs to each change.** It uses OctoOS from the outside, as
  somebody at the keyboard does, and waits for what it expects, never for a
  time. This is a whole one, for a file such as `tests/test_tools.py`:

  ```python
  def test_sorting(image):
      with VM(image) as v:
          v.cmd("write a.txt pears")
          v.cmd("echo apples >> a.txt")
          assert v.cmd("sort a.txt") == "apples\npears\n"
  ```

- `make test T=tools` runs the tests with "tools" in their name. All of them
  take about 20 minutes: GitHub runs them for each pull request.
- The code is plain C, 80 columns, 4 spaces, with short comments that say why.
  There are no libraries, and no warnings from gcc or clang. It has to run on a
  Pentium without SSE, with 4 MB of memory and 16 KB of stack.
- The words on the screen are plain and short. They say what is, and what one
  can do about it.
- What somebody who uses OctoOS has to know goes into [GUIDE.md](GUIDE.md), and
  what is new, in one line, into [CHANGELOG.md](CHANGELOG.md). The guide is a
  page in OctoOS, too, so it only has the marks that `guide.awk` knows.
- If you change a file in `examples/` or `web/`, add its checksum to
  `versions.md5`, so that older disks get it: a test shows the line. If the
  desktop looks different, `make pictures` takes the pictures in the texts anew.
- Programs and files of 1.0 [go on working](TECHNICAL.md#what-stays-as-it-is).

OctoOS stays small on purpose. Some things would be right for another system,
but not for this one: colours, users and passwords, scripts in Web, time zones,
libraries from elsewhere, drivers for today's PCs. If you aren't sure, ask in an
issue first.
