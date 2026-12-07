' GAP: V6 a long line of MIN( calls (M2 in the interpreter)
' STATUS: open
' FIX: upstream-trueup-plan.md T1 (M2); compiler-update-plan.md Phase 3 (V6)
' The interpreter aborts when the MIN( rewrite grows the tokenised line
' past 255 bytes; the VM rejects the same valid line.
x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2)
If x <> 1 Then Error "x =" + Str$(x)
Print "ok"
