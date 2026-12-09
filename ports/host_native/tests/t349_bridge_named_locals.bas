' A bridged statement in a SUB is given the SUB's locals its text names;
' EXECUTE and EVAL can reach any of them.
Dim r$ = ""
g = 100
Dim gq%(2)

Sub S1(p, arr%())
  Local a = 1, b$ = "x", g = 5, unused = 9
  Local q%(2)
  q%(0) = 3 : q%(1) = 1 : q%(2) = 2
  Sort q%()
  If q%(0) <> 1 Or q%(2) <> 3 Then r$ = r$ + "[local array]"
  arr%(0) = 9 : arr%(1) = 8 : arr%(2) = 7
  Sort arr%()
  If arr%(0) <> 7 Then r$ = r$ + "[array param]"
  If Str2Bin(INT8, Bin2Str$(INT8, a)) <> 1 Then r$ = r$ + "[read local]"
  If Str2Bin(INT8, Bin2Str$(INT8, g)) <> 5 Then r$ = r$ + "[local hides global]"
  If Str2Bin(INT8, Bin2Str$(INT8, p)) <> 4 Then r$ = r$ + "[param]"
  If Eval("a + p + unused") <> 14 Then r$ = r$ + "[eval]"
  Execute "b$ = b$ + " + Chr$(34) + "y" + Chr$(34)
  If b$ <> "xy" Then r$ = r$ + "[execute " + b$ + "]"
  Execute "p = p * 2"
  If p <> 8 Then r$ = r$ + "[execute param " + Str$(p) + "]"
  ' a name inside a string counts as named
  Execute "unused = unused + 1"
  If unused <> 10 Then r$ = r$ + "[string name]"
End Sub

Sub S2
  ' the global, where no local of the name is named
  Local h = 1
  If Str2Bin(INT8, Bin2Str$(INT8, g)) <> 100 Then r$ = r$ + "[global]"
  If h <> 1 Then r$ = r$ + "[h]"
End Sub

Function F(x)
  Local y = x * 2
  F = Str2Bin(INT8, Bin2Str$(INT8, y)) + 1
End Function

v = 4
S1 v, gq%()
If v <> 8 Then r$ = r$ + "[by reference " + Str$(v) + "]"
If gq%(0) <> 7 Then r$ = r$ + "[global array]"
S2
If F(3) <> 7 Then r$ = r$ + "[function " + Str$(F(3)) + "]"
For i = 1 To 50 : v = 4 : S1 v, gq%() : Next
If r$ <> "" Then Error r$
Print "ok"
