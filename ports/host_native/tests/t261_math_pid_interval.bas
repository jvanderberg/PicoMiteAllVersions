' RUN_ARGS: --interp
' MATH PID START waits one sample period (T, in seconds) before the first
' callback, then calls back every T seconds until MATH PID STOP.
' Interp-only until the VM dispatches interrupts (compiler-update-plan.md C1).
Dim p!(13)
p!(0) = 1 : p!(5) = 100 : p!(4) = -100 : p!(7) = 100 : p!(6) = -100
p!(8) = 0.05
n = 0
Math PID Init 1, p!(), Cb
Math PID Start 1
Pause 20
If n <> 0 Then Error "PID callback ran" + Str$(n) + " times before one period"
Pause 110
Math PID Stop 1
If n < 1 Then Error "PID callback never ran"
If n > 3 Then Error "PID callback ran too often:" + Str$(n)
m = n
Pause 70
If n <> m Then Error "PID callback ran after STOP"
Print "math pid ok"
End

Sub Cb
  n = n + 1
End Sub
