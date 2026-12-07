' EXPECT_COMPILE: TEXT: interrupt (SETTICK)
' A program that arms an interrupt runs on the interpreter, so the
' interrupt fires.
n = 0
SetTick 5, T
Pause 60
SetTick 0, T
If n = 0 Then Error "SETTICK interrupt never ran"
If MM.Info(Compile) <> "TEXT: interrupt (SETTICK)" Then Error MM.Info(Compile)
Print "ok"
End

Sub T
  n = n + 1
End Sub
