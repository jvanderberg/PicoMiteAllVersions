' EXPECT_COMPILE: VM
' A program that arms an interrupt runs on the VM, which takes it.
n = 0
SetTick 5, T
Pause 60
SetTick 0, T
If n = 0 Then Error "SETTICK interrupt never ran"
If Left$(MM.Info(Compile), 2) <> "VM" Then Error MM.Info(Compile)
Print "ok"
End

Sub T
  n = n + 1
End Sub
