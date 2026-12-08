' Leaving a FOR early, by EXIT FOR or by GOTO, frees its place on the FOR
' stack: hundreds of early exits never run out of nesting
Dim integer i, j, n, m
For i = 1 To 300
  For j = 1 To 5
    If j = 2 Then n = n + 1 : Exit For
  Next
Next
If n <> 300 Then Error "EXIT FOR in a single-line IF: " + Str$(n)
n = 0
For i = 1 To 300
  For j = 1 To 5
    If j = 3 Then
      n = n + 1
      Exit For
    EndIf
  Next
Next
If n <> 300 Then Error "EXIT FOR in an IF block: " + Str$(n)
For i = 1 To 300
  For j = 1 To 5
    If j = 2 Then GoTo skipped
  Next
skipped:
  m = m + j
Next
If m <> 600 Then Error "GOTO out of a FOR: " + Str$(m)
Print "ok"
