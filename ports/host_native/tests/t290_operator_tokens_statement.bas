' EXPECT_BOTH_ERROR: Unknown command
' Two adjacent operator tokens are not a command token: the statement is
' refused, not dispatched to whatever command their bytes decode to.
Print "a"
Not Not
Print "not reached"
