' GAP: C16 LOCAL ... LENGTH does not compile in the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
S
Print "ok"
Sub S
  Local a$(3) Length 4, q$ Length 2
  a$(1) = "abcd" : q$ = "xy"
  If a$(1) + q$ <> "abcdxy" Then Error "LOCAL LENGTH values"
End Sub
