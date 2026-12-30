' Life
'
' A world of cells, invented by John Conway in 1970. A cell
' lives on if two or three of its eight neighbours are alive,
' and a new one is born where there are exactly three.
'
' Draw with the mouse to make cells. The space bar stops the
' time, N makes a new world, and C an empty one.

size = 8
columns = WIDTH / size
rows = HEIGHT / size
DIM cell(columns + 1, rows + 1)     ' 1 if it is alive
DIM around(columns + 1, rows + 1)   ' how many neighbours

running = 1
newworld 25

DO
  IF running THEN onestep
  FOR wait = 1 TO 5
    lookatmouse
    lookatkeys
    PAUSE 0.02
  NEXT wait
LOOP

SUB onestep
  LOCAL c, r
  FOR c = 1 TO columns
    FOR r = 1 TO rows
      n = cell(c - 1, r - 1) + cell(c, r - 1) + cell(c + 1, r - 1)
      n = n + cell(c - 1, r) + cell(c + 1, r)
      n = n + cell(c - 1, r + 1) + cell(c, r + 1)
      around(c, r) = n + cell(c + 1, r + 1)
    NEXT r
  NEXT c
  FOR c = 1 TO columns
    FOR r = 1 TO rows
      n = around(c, r)
      IF cell(c, r) = 0 AND n = 3 THEN change c, r, 1
      IF cell(c, r) = 1 AND (n < 2 OR n > 3) THEN change c, r, 0
    NEXT r
  NEXT c
END SUB

SUB change(c, r, alive)
  cell(c, r) = alive
  COLOR alive                       ' 1 is black, and 0 white
  FILLOVAL (c - 1) * size, (r - 1) * size, size - 1, size - 1
END SUB

' So many of 100 cells are alive.
SUB newworld(percent)
  LOCAL c, r
  FOR c = 1 TO columns
    FOR r = 1 TO rows
      IF RND(100) <= percent THEN change c, r, 1 ELSE change c, r, 0
    NEXT r
  NEXT c
END SUB

SUB lookatmouse
  IF MOUSEB THEN change MOUSEX \ size + 1, MOUSEY \ size + 1, 1
END SUB

SUB lookatkeys
  key$ = INKEY$
  IF key$ = " " THEN running = 1 - running
  IF LOWER$(key$) = "n" THEN newworld 25: running = 1
  IF LOWER$(key$) = "c" THEN newworld 0
END SUB
