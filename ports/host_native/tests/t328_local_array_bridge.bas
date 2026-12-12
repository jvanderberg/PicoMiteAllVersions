' A SUB's local arrays and strings keep their contents across statements the
' VM hands to the interpreter (MM.ErrMsg$ here).
T
Print "done"

Sub T
  Local q$ = "xy", a%(2), f!(2), r$(2), w$
  Print MM.ErrMsg$; q$
  a%(1) = 7 : f!(2) = 1.5 : r$(1) = "abc" : w$ = "w"
  Print MM.ErrMsg$; q$; w$
  Print a%(1); f!(2); " "; r$(1)
  Print MM.ErrMsg$; Len(q$)
  Print a%(1); f!(2); " "; r$(1)
End Sub
