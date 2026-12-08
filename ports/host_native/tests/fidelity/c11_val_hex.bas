' GAP: C11 VAL("&HFF") is 0 in the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 4 (step 4.4)
If Val("&HFF") <> 255 Then Error "Val(&HFF) =" + Str$(Val("&HFF"))
If Val("&O17") <> 15 Then Error "Val(&O17) =" + Str$(Val("&O17"))
If Val("&B101") <> 5 Then Error "Val(&B101) =" + Str$(Val("&B101"))
Print "ok"
