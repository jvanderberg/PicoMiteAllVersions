' OPTION BASE 1 applies to the VM's arrays as to the interpreter's: indices
' start at 1, index 0 is out of range, and storage holds n elements.
Option Base 1
Dim a(3), b%(2, 3), s$(2)
For i = 1 To 3 : a(i) = i * 1.5 : Next
For i = 1 To 2
  For j = 1 To 3
    b%(i, j) = i * 10 + j
  Next
Next
s$(1) = "one" : s$(2) = "two"
If a(1) <> 1.5 Or a(3) <> 4.5 Then Error "1-D base 1"
If b%(1, 1) <> 11 Or b%(2, 3) <> 23 Or b%(2, 1) <> 21 Then Error "2-D base 1"
If s$(1) + s$(2) <> "onetwo" Then Error "string base 1"
t = 0
For i = 1 To 3 : t = t + a(i) : Next
If t <> 9 Then Error "sum" + Str$(t)
Print a(1); a(3); b%(2, 3); s$(2); Bound(a(), 1)
