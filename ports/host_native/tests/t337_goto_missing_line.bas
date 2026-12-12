' EXPECT_BOTH_ERROR: Line number
' A GOTO goes to a line by its number: a program whose lines are not
' numbered has no line 4.
Print "a"
GoTo 4
Print "not here"
Print "line four"
