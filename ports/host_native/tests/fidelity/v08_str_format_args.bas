' GAP: V8 the VM refuses STR$ with format arguments
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
s$ = Str$(3.14159, 0, 3)
If s$ <> "3.142" Then Error "Str$(3.14159, 0, 3) = [" + s$ + "]"
Print "ok"
