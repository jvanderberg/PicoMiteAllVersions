' EXPECT_BOTH_ERROR: Syntax
' EXPECT_ERROR_LINE: 6
' ON with no target after a comma is an error, as is one with no target
' at all.
x = 1
On x GoTo t1,
t1:
Print "no"
