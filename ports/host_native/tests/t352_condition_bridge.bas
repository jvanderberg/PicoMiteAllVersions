' A condition the compiler cannot compile is evaluated by the interpreter,
' and the statement holding it stays compiled: a GOTO, GOSUB or loop in it
' goes where the interpreter would (C10).
Type Pt
  x As Integer
  y As Integer
End Type
Function Area(p As Pt) As Integer
  Area = p.x * p.y
End Function
Function Label(p As Pt) As String
  Label = "pt" + Str$(p.x)
End Function
Sub Grow(p As Pt)
  p.x = p.x + 1
End Sub
Dim a As Pt
a.x = 3 : a.y = 4
If Area(a) > 10 Then GoTo big
Print "small"
big:
Print "area"; Area(a)
If a.x = 3 Then Grow a : GoTo done
Print "not here"
done:
Print a.x
Do While Area(a) < 30
  Grow a
Loop
Print a.x
Do
  Grow a
Loop Until Area(a) >= 40
Print a.x
If Area(a) < 0 Then
  Print "no"
ElseIf Area(a) = 40 Then
  Print "elseif"
EndIf
' FOR bounds, SELECT CASE and ON
a.x = 3
For i = 1 To Area(a) Step Area(a) / 3
  Print i;
Next
Print
Select Case Area(a)
  Case 12
    Print "twelve"
End Select
Select Case Label(a)
  Case "pt3"
    Print "label"
End Select
On Area(a) / 6 GoTo l1, l2
l1:
Print "l1"
l2:
Print "l2"
' a file number in a variable, in a single-line IF
f = 3
Open "t352.txt" For Output As #f
Print #f, "a"
Close #f
Open "t352.txt" For Input As #f
If Not Eof(#f) Then GoTo there
Print "fell through"
there:
Line Input #f, l$
Print "read "; l$
If Eof(#f) Then GoSub sub1 : Print "back"
Close #f
Kill "t352.txt"
' a bridged condition whose text ends in a letter with a compare op's value
LIMIT = 10
If Area(a) > LIMIT Then Print "over" Else Print "under"
n = 0
Do While Area(a) < 3 * LIMIT
  Grow a
  n = n + 1
Loop
Print n
End
sub1:
Print "in sub1"
Return
