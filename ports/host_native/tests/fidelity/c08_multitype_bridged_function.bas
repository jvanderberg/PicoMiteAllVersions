' GAP: C8 multi-typed bridged functions are typed as strings
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
x = Eval("1 + 1")
If x <> 2 Then Error "Eval returned" + Str$(x)
Print "ok"
