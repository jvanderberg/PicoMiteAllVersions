' Interpreter calls made from inside a SUB see its locals and its
' by-reference parameters, and write back through them.
Dim t$ = "g"
Dim n = 3
Dim r$ = ""
Sub S(a$, k)
  Local b$ = "loc"
  Local m$ = MM.ErrMsg$
  Execute "b$ = b$ + a$ + Str$(k)"
  Execute "k = k + 1"
  Execute "a$ = a$ + " + Chr$(34) + "x" + Chr$(34)
  If b$ <> "loc" + Left$(a$, Len(a$) - 1) + Str$(k - 1) Then r$ = r$ + "[b$ " + b$ + "]"
End Sub
Sub L
  Local w = 10, p$ = "p"
  S p$, w
  If w <> 11 Or p$ <> "px" Then r$ = r$ + "[local ref " + Str$(w) + " " + p$ + "]"
End Sub
For i = 1 To 200 : S t$, n : Next
If n <> 203 Then r$ = r$ + "[n " + Str$(n) + "]"
If Len(t$) <> 201 Then r$ = r$ + "[t$ len " + Str$(Len(t$)) + "]"
L
If r$ <> "" Then Error r$
Print "ok"
