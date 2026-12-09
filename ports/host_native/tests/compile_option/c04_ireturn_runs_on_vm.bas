' EXPECT_COMPILE: VM
' A label interrupt handler, ended by IRETURN, runs on the VM.
n = 0
SetTick 5, Handler
Pause 60
SetTick 0, Handler
If n = 0 Then Error "label interrupt never ran"
Print "ok"
End

Handler:
  n = n + 1
  IReturn
