' A one-letter SUB called alone on a line, or after THEN/ELSE, returns
' to the statement after the call.
n = 0
Q
n = n + 10
If n <> 11 Then Error "line after Q did not run: n =" + Str$(n)
Q : n = n + 10
If n <> 22 Then Error "Q : ... failed: n =" + Str$(n)
If n = 22 Then Q
n = n + 10
If n <> 33 Then Error "IF THEN Q failed: n =" + Str$(n)
If n = 0 Then n = 0 Else Q
n = n + 10
If n <> 44 Then Error "ELSE Q failed: n =" + Str$(n)
For i = 1 To 3
  Q
Next
If n <> 47 Then Error "Q in a FOR loop failed: n =" + Str$(n)
Print "one-letter sub ok"; n
End

Sub Q
  n = n + 1
End Sub
