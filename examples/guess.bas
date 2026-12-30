' Guess
'
' The computer thinks of a number, and you find it out. This
' program shows PRINT, which writes something, INPUT, which
' waits for an answer, and DO, which does things again.

most = 100

DO
  CLS
  PRINT "I am thinking of a number from 1 to "; most; "."
  PRINT

  number = RND(most)
  tries = 0

  DO
    INPUT "What is it? ", guess
    tries = tries + 1
    IF guess < number THEN PRINT "More than that."
    IF guess > number THEN PRINT "Less than that."
  LOOP UNTIL guess = number

  PRINT
  PRINT "Yes, it is "; number; "! You needed "; tries; " tries."
  IF tries <= 7 THEN PRINT "Well done."
  PRINT

  INPUT "Once more (y or n)? ", answer$
LOOP WHILE LOWER$(LEFT$(answer$, 1)) = "y"

PRINT "Goodbye."

' Things to try:
' - Let the number go up to 1000. How many tries is good then?
' - Count the games, and show how many tries they took.
