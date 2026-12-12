' GAP: irq_scope
' STATUS: fixed
' FIX: branch review regressions
Dim a%=5, seen%=0, nested%=0
foo
If seen%<>5 Or nested%<>11 Then Error "interrupt scope"
Print "ok"
End
Sub foo
 Local a%=9
 SetTick 3,handler
 Pause 40
 If a%<>9 Then Error "interrupted local lost"
End Sub
Sub inner
 Local a%=11
 nested%=Val(Str$(a%,3))
End Sub
handler:
 SetTick 0,handler
 seen%=Val(Str$(a%,3))
 inner
 IReturn
