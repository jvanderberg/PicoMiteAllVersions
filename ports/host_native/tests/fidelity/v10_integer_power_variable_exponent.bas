' GAP: V10 integer ^ with a variable exponent is a float in the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' The interpreter's result type follows the exponent's sign at run time:
' an integer for >= 0, a float for < 0. The VM types the expression at
' compile time and gives a float, which prints 2 ^ 62 as 4.611686018e+18.
e% = 62
p$ = Str$(2 ^ e%)
If p$ <> "4611686018427387904" Then Error "2 ^ e% = " + p$
Print "ok"
