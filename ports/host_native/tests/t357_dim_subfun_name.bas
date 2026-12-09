' EXPECT_BOTH_ERROR: A sub/fun has the same name: COUNT
' EXPECT_ERROR_LINE: 7
' A variable the main program DIMs with the name of a FUNCTION defined
' later is an error when the DIM runs, as in the interpreter, after the
' lines before it have run.
Print "before"
Dim n%, count%
Function Count%(n%)
  Count% = n% * 2
End Function
count% = Count%(4)
Print count%
