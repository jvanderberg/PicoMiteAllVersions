' EXPECT_BOTH_ERROR: boom
' A single-line IF without ELSE is two statements for ON ERROR SKIP: the IF
' and its THEN statement. SKIP 1 is used up by the IF, so the error stops
' the program.
z = 0
On Error Skip 1
If 1 Then Error "boom"
Print "not reached"
