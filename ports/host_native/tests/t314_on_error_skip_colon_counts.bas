' EXPECT_BOTH_ERROR: boom
' Each ':' statement counts for ON ERROR SKIP: SKIP 2 covers the PRINT and
' the first ERROR, not the second.
z = 0
On Error Skip 2
Print "A" : Error "skipped" : Error "boom"
Print "not reached"
