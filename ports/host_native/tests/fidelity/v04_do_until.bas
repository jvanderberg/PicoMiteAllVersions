' GAP: V4 DO UNTIL is a syntax error in the interpreter
' STATUS: fixed
' FIX: upstream-trueup-plan.md T2
i = 0
Do Until i >= 3
  i = i + 1
Loop
If i <> 3 Then Error "i =" + Str$(i)
' true on entry: the body never runs
n = 0
Do Until 1
  n = n + 1
Loop
If n <> 0 Then Error "DO UNTIL 1 ran" + Str$(n) + " times"
' nested, with DO WHILE inside
c = 0
a = 0
Do Until a = 2
  a = a + 1
  b = 0
  Do While b < 3
    b = b + 1
    c = c + 1
  Loop
Loop
If c <> 6 Then Error "c =" + Str$(c)
Print "ok"
