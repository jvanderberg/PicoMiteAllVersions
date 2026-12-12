' A command that keeps a pointer to its variable past the statement (here
' MATH PID INIT, whose array is used on every tick) refuses a LOCAL, and a
' parameter that carries the caller's LOCAL. A global, a global handed down
' as a parameter, and a STATIC pass.
Dim g(13)
g(0) = 1 : g(8) = 0.1
Math PID Init 1, g(), Tick
Print "global ok"
Math PID Stop 1
WithLocal
Passed g()
Math PID Stop 1
WithStatic
Math PID Stop 1
Caller
Print "done"
Sub WithLocal
  Local l(13)
  l(8) = 0.1
  On Error Skip
  Math PID Init 1, l(), Tick
  Print "local: "; MM.ErrMsg$
End Sub
Sub Passed a()
  Math PID Init 1, a(), Tick
  Print "parameter carrying a global ok"
End Sub
Sub WithStatic
  Static s(13)
  s(8) = 0.1
  Math PID Init 1, s(), Tick
  Print "static ok"
End Sub
Sub Caller
  Local c(13)
  c(8) = 0.1
  Inner c()
End Sub
Sub Inner a()
  On Error Skip
  Math PID Init 1, a(), Tick
  Print "parameter carrying a local: "; MM.ErrMsg$
End Sub
Sub Tick
End Sub
