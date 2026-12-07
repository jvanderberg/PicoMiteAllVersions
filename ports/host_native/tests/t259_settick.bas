' RUN_ARGS: --interp
' SETTICK fires its interrupt SUB, PAUSE/RESUME and period 0 stop it.
' Interp-only until the VM dispatches interrupts (compiler-update-plan.md C1).
n = 0
SetTick 5, T
Pause 100
SetTick 0, T
If n < 5 Then Error "SETTICK fired" + Str$(n) + " times in 100 ms"
If n > 25 Then Error "SETTICK fired too often:" + Str$(n)

' Period 0 switches it off
m = n
Pause 30
If n <> m Then Error "SETTICK kept firing after period 0"

' PAUSE holds it; RESUME restarts it
n = 0
SetTick 5, T, 2
SetTick Pause, T, 2
Pause 40
If n <> 0 Then Error "SETTICK fired while paused:" + Str$(n)
SetTick Resume, T, 2
Pause 40
If n = 0 Then Error "SETTICK did not fire after RESUME"
SetTick 0, T, 2
Print "settick ok"
End

Sub T
  n = n + 1
End Sub
