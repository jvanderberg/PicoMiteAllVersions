' A statement the interpreter runs inside a SUB sees the SUB's locals and
' parameters with the types they were declared AS: an unsuffixed AS INTEGER
' or AS STRING one is not the default type to it.
Type Pt
  x As Integer
End Type
Function Area(p As Pt) As Integer
  Area = p.x
End Function
Dim q As Pt
q.x = 5
Sub T(a As Integer, b As Integer, s As String)
  Local total As Integer
  Local f As Float
  total = a + b + Area(q)
  Print total
  Print Area(q) + a
  f = Area(q) / 2 + b
  Print f
  s = s + Str$(Area(q))
  Print s
End Sub
T 20, 22, "q"
