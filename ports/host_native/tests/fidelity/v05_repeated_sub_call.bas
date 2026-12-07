' GAP: V5 three calls to the same SUB on one line fail to compile in the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
n = 0
T : T : T
If n <> 3 Then Error "n =" + Str$(n)
Print "ok"
End

Sub T
  n = n + 1
End Sub
