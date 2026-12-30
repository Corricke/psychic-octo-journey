' Curves
'
' A wheel rolls along the inside of a ring, and a pen in the
' wheel draws a line. Click for the next curve, which is
' always another one.

middlex = WIDTH / 2
middley = HEIGHT / 2
ring = 120

DO
  wheel = 20 + RND(80)
  hole = wheel * (0.4 + RND * 0.6)    ' where the pen is
  turns = wheel / divisor(ring, wheel)

  CLS
  way = ring - wheel
  x = middlex + way + hole
  y = middley
  steps = turns * 120

  FOR i = 1 TO steps
    a = i / 120 * 2 * PI
    b = a * way / wheel
    oldx = x: oldy = y
    x = middlex + way * COS(a) + hole * COS(b)
    y = middley + way * SIN(a) - hole * SIN(b)
    LINE oldx, oldy, x, y
    IF i MOD 10 = 0 THEN PAUSE 0.01
    IF MOUSEB THEN EXIT FOR
  NEXT i

  ' If nobody has clicked, look at it for a while.
  IF i > steps THEN
    FOR i = 1 TO 40
      PAUSE 0.1
      IF MOUSEB THEN EXIT FOR
    NEXT i
  END IF
LOOP

' The largest number that divides both: after so many turns the
' wheel is where it was at the beginning.
FUNCTION divisor(a, b)
  LOCAL rest
  DO WHILE b > 0
    rest = a MOD b
    a = b
    b = rest
  LOOP
  RETURN a
END FUNCTION
