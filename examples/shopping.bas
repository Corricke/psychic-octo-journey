' Shopping list
'
' Type what you need, and press Enter. Click on what you have
' got, and it goes away. The list is in the file shopping.txt,
' so it is still there next time.

WINDOW 256, 256
DIM item$(1000)
IF EXISTS("shopping.txt") THEN
  OPEN "shopping.txt" FOR INPUT AS #1
  DO UNTIL EOF(1)
    n = n + 1: LINE INPUT #1, item$(n)
  LOOP
  CLOSE #1
END IF

DO
  show
  PAUSE 0.02
  k$ = INKEY$
  IF LEN(k$) = 1 AND LEN(new$) < 30 THEN new$ = new$ + k$
  IF k$ = "BACKSPACE" THEN new$ = LEFT$(new$, LEN(new$) - 1)
  IF k$ = "ENTER" AND new$ <> "" THEN
    n = n + 1: item$(n) = new$: new$ = "": save
  END IF
  row = INT((MOUSEY - 10) / 16)
  IF MOUSEB AND row >= 1 AND row <= seen THEN away row
LOOP

' There is room for 13 of them, and for what is being typed.
SUB show
  LOCAL i
  CLS
  TEXT 12, 5, "Shopping list", 1
  LINE 12, 20, WIDTH - 13, 20
  seen = n
  IF n > 13 THEN seen = 12: TEXT 30, 219, "and " + STR$(n - 12) + " more", 1
  FOR i = 1 TO seen
    BOX 12, 12 + i * 16, 10, 10
    TEXT 30, 11 + i * 16, item$(i), 1
  NEXT i
  TEXT 30, 27 + MIN(n, 13) * 16, new$ + "_", 1
END SUB

' First it gets a tick, and then the others move up.
SUB away(row)
  LOCAL i
  LINE 14, 16 + row * 16, 16, 19 + row * 16
  LINE 16, 19 + row * 16, 23, 9 + row * 16
  DO: PAUSE 0.3: LOOP WHILE MOUSEB
  FOR i = row TO n - 1: item$(i) = item$(i + 1): NEXT i
  n = n - 1: save
END SUB

SUB save
  LOCAL i
  OPEN "shopping.txt" FOR OUTPUT AS #1
  FOR i = 1 TO n: PRINT #1, item$(i): NEXT i
  CLOSE #1
END SUB
