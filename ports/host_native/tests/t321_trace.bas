' TRACE ON prints each line number as the line starts, in SUBs and loops
' too, and TRACE LIST lists the lines run last. Compare mode checks that
' every engine prints the same.
Sub Twice(n)
  b = n * 2
End Sub
Trace On
a = 1
For i = 1 To 2
  Twice i
Next
Trace Off
Print
Trace List 8
Print
Print "ok"
