' SUBs, FUNCTIONs, labels and the line numbers that GOTO, GOSUB, RESTORE, IF
' and ON name are found through one index. Names that share a first letter
' and hash buckets, a label written in another case, a FUNCTION with a
' suffix, numbered lines reached by literal numbers, ON
' lists mixing numbers and labels, a GOSUB to a line worked out at run time,
' and RESTORE to a line and to a label.
Dim s%
For i% = 1 To 3
  aa : ab : ac : ba : bb
Next
Print s%
Print fa(2) + fb(3); fc$(1); fd%(4)
GoSub Sub.One
GoSub sub.two
GoSub 1000
GoSub 1000 + 10
k% = 2
On k% GoSub 1000, Sub.Two, 1010
k% = 3
On k% GoSub 1000, Sub.Two, 1010
If k% = 3 Then GoSub 1010 Else GoSub 1000
If k% = 4 Then GoSub 1010 Else GoSub 1000
Restore Data.Two
Read a$ : Print a$
Restore 2000
Read a$ : Print a$
GoTo Skip.Over
Print "not skipped"
Skip.Over:
Print "ok"
End
Sub.One:
  Print "label one" : Return
SUB.TWO:
  Print "label two" : Return
1000 Print "line 1000" : Return
1010 Print "line 1010" : Return
2000 Data "data at 2000"
Data.Two:
Data "data at label"
Sub aa
  s% = s% + 1
End Sub
Sub ab
  s% = s% + 10
End Sub
Sub ac
  s% = s% + 100
End Sub
Sub ba
  s% = s% + 1000
End Sub
Sub bb
  s% = s% + 10000
End Sub
Function fa(x)
  fa = x * 10
End Function
Function fb(x)
  fb = x * 100
End Function
Function fc$(x)
  fc$ = Str$(x)
End Function
Function fd%(x)
  fd% = x * 2
End Function
