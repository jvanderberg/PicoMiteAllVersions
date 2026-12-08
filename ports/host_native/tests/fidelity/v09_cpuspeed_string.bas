' RUN_ARGS: --interp
' GAP: V9 MM.INFO(CPUSPEED) is not a string on host
' STATUS: fixed
' FIX: upstream-trueup-plan.md T2
' Every port shares the device fun_info, which returns the clock in Hz as
' a string. The host has no CPU clock setting and reports "0". Interpreter
' only: the VM's MM.INFO is V7.
s$ = MM.Info$(CPUSPEED)
If Str$(Val(s$), 0) <> s$ Then Error "CPUSPEED not a number: " + s$
n = Val(MM.Info(CPUSPEED))
If n < 0 Then Error "Val(MM.Info(CPUSPEED)) =" + Str$(n)
Print "ok"
