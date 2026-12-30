' Mirror
'
' Draw with the mouse: each line appears eight times. The
' keys 1 to 9 make the pen thinner or wider, and C clears
' the picture.

middlex = WIDTH / 2
middley = HEIGHT / 2
PEN 2
help

DO
  x = MOUSEX - middlex
  y = MOUSEY - middley

  IF MOUSEB THEN
    IF drawing = 0 THEN     ' the line begins here
      oldx = x
      oldy = y
      drawing = 1
    END IF
    lines oldx, oldy, x, y
    lines oldy, oldx, y, x
  ELSE
    drawing = 0
  END IF
  oldx = x
  oldy = y

  key$ = UPPER$(INKEY$)
  IF key$ >= "1" AND key$ <= "9" THEN PEN VAL(key$)
  IF key$ = "C" THEN CLS: help
  PAUSE 0.01
LOOP

' One line, and its mirror images on all four sides.
SUB lines(x1, y1, x2, y2)
  LINE middlex + x1, middley + y1, middlex + x2, middley + y2
  LINE middlex - x1, middley + y1, middlex - x2, middley + y2
  LINE middlex + x1, middley - y1, middlex + x2, middley - y2
  LINE middlex - x1, middley - y1, middlex - x2, middley - y2
END SUB

SUB help
  TEXT 4, HEIGHT - 14, "Draw with the mouse. 1 to 9: pen. C: clear."
END SUB
