' A name is one variable whatever suffix it is written with, as the
' interpreter keeps it: X, X! and (once declared AS) the bare name.
x = 1
x! = x! + 1
If x <> 2 Then Error "x and x! are one variable:" + Str$(x)

Dim n As Integer
n = 2.6
n% = n% + 1
If n <> 4 Or n% <> 4 Then Error "n and n% are one variable:" + Str$(n)

Dim Integer m
m% = 7
If m <> 7 Then Error "DIM INTEGER m is m%"

Const k = 5
If k% <> 5 Then Error "CONST k is k%:" + Str$(k%)

s$ = "text"
If s$ <> "text" Then Error "s$"

' A SUB before the DIM in the source runs after it: it sees the declared type
GoTo main
Sub ShowG
  Print "g ="; g
  g = g + 0.75
End Sub
main:
Dim g As Integer
g = 3
ShowG
If g <> 4 Then Error "the SUB's g is the integer g:" + Str$(g)

' The parameters and locals of a SUB follow the same rule
Sub Twice(a%)
  Local b As Integer
  b = a% * 2
  Print "twice"; b%
End Sub
Twice 21

' ERASE and DIM again
Dim e%
e% = 1
Erase e%
Dim e% = 9
If e% <> 9 Then Error "DIM after ERASE"

Function Half(v As Integer) As Integer
  Half = v / 2
End Function
If Half(7) <> 4 Then Error "Half returns an integer"
Print "ok"
