' EXPECT_BOTH_ERROR: Expected a number
' EXPECT_ERROR_LINE: 9
' A string where a condition goes is the interpreter's error when the
' condition is tested, on its line.
a$ = "x" : n = 0
Do While n < 2
  n = n + 1
Loop
If a$ Then Print "no"
