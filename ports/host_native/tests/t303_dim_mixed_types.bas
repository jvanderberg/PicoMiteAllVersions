' A DIM line that declares arrays and scalars together gives the scalars the
' line's type too, with or without an initialiser
Dim integer a(3), ad
ad = 7.6
If ad <> 8 Then Error "scalar after an array: " + Str$(ad)
Dim integer q, r(2)
q = 7.6
If q <> 8 Then Error "scalar before an array: " + Str$(q)
Dim integer u(2), v(2), w = 9
If w <> 9 Then Error "initialiser: " + Str$(w)
w = 3.7
If w <> 4 Then Error "initialised scalar keeps INTEGER: " + Str$(w)
Dim s2$, z$(2) = ("p", "q", "r")
s2$ = "hi"
If s2$ + z$(1) <> "hiq" Then Error "string scalar and array"
Dim float f1 = 2.5, g1(1)
If f1 <> 2.5 Then Error "float initialiser: " + Str$(f1)
Dim string t3, k3(1)
t3 = "s"
If t3 <> "s" Then Error "DIM STRING scalar"
Print "ok"
