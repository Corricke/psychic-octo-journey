' Tune
'
' Plays the "Ode to Joy" by Ludwig van Beethoven, and writes
' down the notes. They are in the DATA lines at the end: a
' letter for each note, with 2 for one that is twice as long,
' 8 for half as long, and a dot to make it longer. < and > go
' down and up by eight notes.

TEXT 12, 8, "Ode to Joy", 1
top = -32

DO
  READ note$
  IF note$ = "end" THEN EXIT DO
  IF note$ = "|" THEN
    LINE x, top, x, top + 32
    x = x + 10
    IF x > WIDTH - 60 THEN x = 0    ' no room for another bar
  ELSE
    IF x = 0 THEN staff
    draw note$
    PAUSE 0
    PLAY "T132 O5 " + note$
  END IF
LOOP

' Five lines further down, for the next notes.
SUB staff
  LOCAL i
  top = top + 60
  FOR i = 0 TO 4
    LINE 12, top + i * 8, WIDTH - 12, top + i * 8
  NEXT i
  x = 24
END SUB

' A note: the higher it sounds, the further up it is.
SUB draw(note$)
  LOCAL i, y, long
  y = top + 40 - INSTR("CDEFGAB", LEFT$(note$, 1)) * 4 + 4
  IF LEFT$(note$, 1) = "<" THEN y = top + 52
  long = INSTR(note$, "2")
  IF long THEN
    PEN 2: OVAL x, y - 4, 11, 8: PEN 1
  ELSE
    FILLOVAL x, y - 4, 11, 8
  END IF
  LINE x + 10, y, x + 10, y - 24
  IF INSTR(note$, "8") THEN LINE x + 10, y - 24, x + 16, y - 16
  IF INSTR(note$, ".") THEN FILLBOX x + 14, y - 3, 2, 2
  x = x + 18
  FOR i = top + 40 TO y STEP 8          ' it is below the five lines
    LINE x - 21, i, x - 4, i
  NEXT i
END SUB

DATA E, E, F, G, |, G, F, E, D, |, C, C, D, E, |, E., D8, D2, |
DATA E, E, F, G, |, G, F, E, D, |, C, C, D, E, |, D., C8, C2, |
DATA D, D, E, C, |, D, E8, F8, E, C, |, D, E8, F8, E, D, |
DATA C, D, <G2>, |
DATA E, E, F, G, |, G, F, E, D, |, C, C, D, E, |, D., C8, C2, |
DATA end
