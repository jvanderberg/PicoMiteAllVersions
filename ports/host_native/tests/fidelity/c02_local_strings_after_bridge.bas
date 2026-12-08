' GAP: C2 local strings are corrupted after a bridged statement
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 5
' SORT is bridged to the interpreter.
Dim g%(2) = (3, 1, 2)
S
Print "ok"
End

Sub S
  Local a$ = "one", b$ = "two", c$ = "three", d$ = "four", e$ = "five"
  Sort g%()
  Local t$ = a$ + "-" + b$
  If a$ <> "one" Then Error "a$ = " + a$
  If b$ <> "two" Then Error "b$ = " + b$
  If c$ <> "three" Then Error "c$ = " + c$
  If d$ <> "four" Then Error "d$ = " + d$
  If e$ <> "five" Then Error "e$ = " + e$
  If t$ <> "one-two" Then Error "t$ = " + t$
End Sub
