' GAP: V7 the VM refuses MM.INFO( for every key except HRES, VRES,
' FONTWIDTH and FONTHEIGHT
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
f = MM.Info(FCOLOUR)
If f <> RGB(WHITE) Then Error "MM.Info(FCOLOUR) =" + Str$(f)
Print "ok"
