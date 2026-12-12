' GAP: C1 interrupts do not run under FRUN
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 5
n = 0
SetTick 5, T
Pause 60
SetTick 0, T
If n = 0 Then Error "SETTICK interrupt never ran"
Print "ok"
End

Sub T
  n = n + 1
End Sub
