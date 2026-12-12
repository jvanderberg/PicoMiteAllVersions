' The heap's top-down search starts at a hint below the pages known to be in
' use. Arrays of mixed sizes are made and erased in a pseudo-random order so
' frees open holes above and below the hint, LOCAL arrays and strings are
' taken from the holes between, and every live array's contents are checked
' after each step: a search that handed out a page still in use, or freed
' the wrong pages, shows up as corrupted data.
Option Explicit
Dim integer seed = 12345, iter, slot, live(3), n(3), k(3), i
Dim integer s0(1), s1(1), s2(1), s3(1)
For i = 0 To 3 : live(i) = 1 : n(i) = 1 : k(i) = 1 : Next i
Fill s0(), 1, 1, 0 : Fill s1(), 1, 1, 1 : Fill s2(), 1, 1, 2 : Fill s3(), 1, 1, 3

Function Rand(m As integer) As integer
  seed = (seed * 1103515245 + 12345) And &H7FFFFFFF
  Rand = (seed \ 65536) Mod m
End Function

Sub Fill(a() As integer, cnt As integer, kk As integer, sl As integer)
  Local integer j
  For j = 0 To cnt
    a(j) = j * kk + sl
  Next j
End Sub

Function Bad(a() As integer, cnt As integer, kk As integer, sl As integer) As integer
  Local integer j
  For j = 0 To cnt
    If a(j) <> j * kk + sl Then Bad = 1 : Exit Function
  Next j
End Function

Sub Churn(depth As integer)
  Local integer t(Rand(400) + 1)
  Local string w$ = String$(Rand(200) + 1, 65 + depth)
  t(0) = depth
  If depth > 0 Then Churn depth - 1
  If t(0) <> depth Or Left$(w$, 1) <> Chr$(65 + depth) Then Error "LOCAL corrupted"
End Sub

Sub CheckAll
  If live(0) Then If Bad(s0(), n(0), k(0), 0) Then Error "s0 corrupted"
  If live(1) Then If Bad(s1(), n(1), k(1), 1) Then Error "s1 corrupted"
  If live(2) Then If Bad(s2(), n(2), k(2), 2) Then Error "s2 corrupted"
  If live(3) Then If Bad(s3(), n(3), k(3), 3) Then Error "s3 corrupted"
End Sub

For iter = 1 To 160
  slot = Rand(4)
  If live(slot) Then
    Select Case slot
      Case 0 : Erase s0
      Case 1 : Erase s1
      Case 2 : Erase s2
      Case 3 : Erase s3
    End Select
    live(slot) = 0
  Else
    n(slot) = Rand(1500) + 1 : k(slot) = Rand(97) + 1
    Select Case slot
      Case 0 : Dim integer s0(n(0)) : Fill s0(), n(0), k(0), 0
      Case 1 : Dim integer s1(n(1)) : Fill s1(), n(1), k(1), 1
      Case 2 : Dim integer s2(n(2)) : Fill s2(), n(2), k(2), 2
      Case 3 : Dim integer s3(n(3)) : Fill s3(), n(3), k(3), 3
    End Select
    live(slot) = 1
  End If
  Churn Rand(4)
  CheckAll
Next iter
Print "heap reuse ok"
