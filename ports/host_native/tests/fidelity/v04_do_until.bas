' GAP: V4 DO UNTIL is a syntax error in the interpreter
' STATUS: open
' FIX: upstream-trueup-plan.md T2
i = 0
Do Until i >= 3
  i = i + 1
Loop
If i <> 3 Then Error "i =" + Str$(i)
Print "ok"
