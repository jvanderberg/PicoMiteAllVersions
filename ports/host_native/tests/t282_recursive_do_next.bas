' DO ... LOOP and a bare NEXT inside a recursive SUB: each call's loop is its own
Dim total% = 0
Sub RD(n%)
  Local i% = 0
  Do
    i% = i% + 1
    total% = total% + 1
    If n% > 0 Then RD(n% - 1)
  Loop Until i% >= 2
End Sub
Sub RF(n%)
  Local i%
  For i% = 1 To 2
    total% = total% + 1
    If n% > 0 Then RF(n% - 1)
  Next
End Sub
Function FD%(n%)
  Local i% = 0, c% = 0
  Do While i% < 2
    i% = i% + 1
    c% = c% + 1
    If n% > 0 Then c% = c% + FD%(n% - 1)
  Loop
  FD% = c%
End Function
RD(3)
Print "DO in SUB"; total%
total% = 0
RF(3)
Print "NEXT in SUB"; total%
Print "DO in FUNCTION"; FD%(3)
If total% <> 30 Then Error "NEXT in SUB:" + Str$(total%)
If FD%(3) <> 30 Then Error "DO in FUNCTION:" + Str$(FD%(3))
