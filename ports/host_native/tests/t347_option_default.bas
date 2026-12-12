' OPTION DEFAULT gives a name without a suffix its type: variables, the
' parameters and return values of FUNCTIONs, wherever they are defined.
Function Scale(a)
  Scale = a * 1.6
End Function
Option Default Integer
x = 2.6
If x <> 3 Then Error "x is an integer:" + Str$(x)
If Scale(2) <> 3 Then Error "Scale is an integer function:" + Str$(Scale(2))
Dim y
y = 7 / 2
If y <> 4 Then Error "DIM y is an integer:" + Str$(y)
f! = 2.5
If f! <> 2.5 Then Error "f! stays a float"
Sub Show(v)
  Local w
  w = v / 4
  Print "show"; w
End Sub
Show 10
Print "ok"
