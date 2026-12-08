' An error under ON ERROR IGNORE abandons the rest of its statement and
' carries on with the next one, in every engine: the next ':' statement,
' or the next line. A single-line IF is one statement up to its THEN
' statement; inside a FUNCTION or SUB the body carries on.
Dim r$ = ""
z = 0
Function F(a)
  F = 1 / a
  r$ = r$ + "f"
End Function
Sub S(a)
  y = 1 / a
  r$ = r$ + "s"
End Sub
On Error Ignore
If 1 / z Then r$ = r$ + "A" : r$ = r$ + "B"
r$ = r$ + "C"
If 1 Then y = 1 / z : r$ = r$ + "D"
If 1 Then y = 1 / z Else r$ = r$ + "x"
If 0 Then r$ = r$ + "x" Else y = 1 / z : r$ = r$ + "E"
x = 0 : x = 5 + 1 / z : r$ = r$ + Str$(x)
v = F(0) + 7
S 0
k$ = "keep"
k$ = Format$(1.5, String$(250, "a") + "%20.3f") : r$ = r$ + k$
On Error Abort
If r$ <> "BCDE0fskeep" Then Error "r$ = " + r$
If v <> 7 Then Error "v =" + Str$(v)
Print r$
