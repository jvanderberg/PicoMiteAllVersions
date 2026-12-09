' EXPECT_BOTH_ERROR: Expected a string
' EXPECT_ERROR_LINE: 9
' A type error the compiler finds is the interpreter's when its line runs:
' the program runs up to it, and the error is reported on its line.
Sub Show(k%)
  Print "k"; k%
End Sub
Show 1
Print Len(5)
Show 2
