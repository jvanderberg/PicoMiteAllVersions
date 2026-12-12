' GAP: dotted
' STATUS: fixed
' FIX: branch review regressions
foo
Print "ok"
Sub foo
 Local a.b%=5
 If Val(Str$(a.b%,3))<>5 Then Error "missing local"
 If Peek(Var a.b%,0)<>5 Then Error "missing dotted name"
End Sub
