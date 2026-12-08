' A struct member read inside an array's index does not change the type of
' the array element the index selects
Type Pt
  x As Float
  y As Integer
End Type
Dim pp As Pt
pp.x = 1.5
pp.y = 2
Dim f(5)
f(1) = 11 : f(2) = 22
Dim n%(5)
n%(2) = 7
Print f(pp.y); f(pp.x + 0.5); n%(pp.y)
If f(pp.y) <> 22 Then Error "f(pp.y) =" + Str$(f(pp.y))
If n%(pp.y) <> 7 Then Error "n%(pp.y) =" + Str$(n%(pp.y))
s = f(pp.y) + 1
If s <> 23 Then Error "f(pp.y) + 1 =" + Str$(s)
