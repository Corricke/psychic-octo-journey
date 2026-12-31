' Bricks
'
' Move the paddle with the mouse, and click to throw the ball.
' A brick in a higher row gives more points. The best result is
' kept in the file bricks.txt.

rows = 5: columns = 12
bw = WIDTH / columns: bh = 12       ' the size of a brick
top = 24
paddle = 52                         ' how wide it is
floor = HEIGHT - 12
DIM brick(columns, rows)

IF EXISTS("bricks.txt") THEN
  OPEN "bricks.txt" FOR INPUT AS #1
  INPUT #1, best
  CLOSE #1
END IF

DO
  points = 0
  record = 0
  balls = 3
  speed = 4
  wall
  DO WHILE balls > 0
    throw
    play
  LOOP
  picture
  IF record THEN
    message "Game over. Your best so far! Click to play again."
  ELSE
    message "Game over. Click to play again."
  END IF
  waitforclick
LOOP

' All bricks are there again.
SUB wall
  LOCAL c, r
  FOR c = 1 TO columns
    FOR r = 1 TO rows
      brick(c, r) = 1
    NEXT r
  NEXT c
  left = columns * rows
END SUB

' The ball lies on the paddle until somebody clicks. MOUSEB
' also tells of a click while the last ball was flying, so it
' has to be 0 once before one counts.
SUB throw
  LOCAL ready, click
  SOUND 0
  DO
    y = floor - 5
    x = place() + 8
    picture
    message "Click to throw the ball."
    PAUSE 0.02
    click = MOUSEB
    IF click = 0 THEN ready = 1
  LOOP UNTIL ready AND click
  dx = speed / 2
  dy = -speed
END SUB

SUB play
  LOCAL c, r
  DO
    x = x + dx
    y = y + dy
    IF x < 4 THEN dx = ABS(dx): tone 300
    IF x > WIDTH - 4 THEN dx = -ABS(dx): tone 300
    IF y < 24 THEN dy = ABS(dy): tone 300

    ' The paddle: at its ends the ball flies off sideways.
    IF dy > 0 AND y > floor - 4 AND y < floor + 6 THEN
      IF ABS(x - place()) < paddle / 2 + 4 THEN
        dy = -speed
        dx = (x - place()) / paddle * 2 * speed
        tone 400
      END IF
    END IF

    ' Is there a brick?
    c = INT(x / bw) + 1
    r = INT((y - top) / bh)
    IF c >= 1 AND c <= columns AND r >= 1 AND r <= rows THEN
      IF brick(c, r) THEN
        brick(c, r) = 0
        dy = -dy
        points = points + (rows - r + 1) * 10
        tone 500 + (rows - r) * 100
        left = left - 1
        IF left = 0 THEN wall: speed = speed + 0.5: EXIT SUB
      END IF
    END IF

    picture
    PAUSE 0.02
    quiet
  LOOP UNTIL y > HEIGHT + 5
  balls = balls - 1
  IF points > best THEN remember
  SOUND 150, 0.4
END SUB

' After each ball: so nothing is lost if somebody closes the
' window in the middle of a game. If the disk is full, the game
' goes on without that, and `message` says so.
SUB remember
  record = 1
  best = points
  ON ERROR RESUME NEXT
  OPEN "bricks.txt" FOR OUTPUT AS #1
  PRINT #1, best
  CLOSE #1
  unsaved = ERR
END SUB

' Where the middle of the paddle is.
FUNCTION place()
  RETURN MAX(paddle / 2, MIN(WIDTH - paddle / 2, MOUSEX))
END FUNCTION

SUB picture
  LOCAL c, r
  CLS
  TEXT 6, 2, "Points: " + STR$(points), 1
  TEXT 160, 2, "Best: " + STR$(MAX(points, best)), 1
  TEXT WIDTH - 60, 2, "Balls: " + STR$(balls), 1
  LINE 0, 19, WIDTH, 19
  FOR r = 1 TO rows
    FOR c = 1 TO columns
      IF brick(c, r) THEN
        COLOR r
        FILLBOX (c - 1) * bw + 1, top + r * bh, bw - 2, bh - 2
        COLOR 1
        BOX (c - 1) * bw + 1, top + r * bh, bw - 2, bh - 2
      END IF
    NEXT c
  NEXT r
  FILLBOX place() - paddle / 2, floor, paddle, 6
  FILLCIRCLE x, y, 4
END SUB

SUB message(a$)
  TEXT WIDTH / 2 - LEN(a$) * 3, 150, a$, 1
  IF unsaved THEN TEXT 90, 170, "The best result couldn't be saved.", 1
END SUB

SUB waitforclick
  DO: PAUSE 0.02: LOOP WHILE MOUSEB     ' not an earlier one
  DO: PAUSE 0.02: LOOP UNTIL MOUSEB
END SUB

' A tone that is over after three pictures.
SUB tone(hz)
  SOUND hz
  ends = 3
END SUB

SUB quiet
  ends = ends - 1
  IF ends = 0 THEN SOUND 0
END SUB
