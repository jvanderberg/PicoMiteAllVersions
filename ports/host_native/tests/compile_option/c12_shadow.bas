' MODE: --run-shadow
' EXPECT_COMPILE: VM
' EXPECT_OUTPUT: OPTION COMPILE SHADOW
' EXPECT_OUTPUT:  12 7 abc 6 12
' OPTION COMPILE SHADOW runs the program on the VM with each value checked
' against the interpreter: one whose values agree runs as under ON.
Option List
Dim a(3)
x% = 7 / 2 * 3
y = x% / 2 - 0.5 + 2
s$ = "ab" + Chr$(99)
For i = 1 To 3
  a(i) = i * 2
Next
Sub Twice(n As Integer, r As Integer)
  Local t As Integer
  t = n * 2
  r = t
End Sub
Twice 6, r%
Print x% + 1; y; " "; s$; a(3); r%
