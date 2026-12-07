' GAP: V9 MM.INFO(CPUSPEED) is not a string on host
' STATUS: open
' FIX: upstream-trueup-plan.md T2
' The device's fun_info returns a string. Host ports link a stub
' fun_info (host_peripheral_stubs.c) that returns 0 for keys it lacks.
s = Val(MM.Info(CPUSPEED))
If s <= 0 Then Error "Val(MM.Info(CPUSPEED)) =" + Str$(s)
Print "ok"
