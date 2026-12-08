' RUN_ARGS: --interp
' SETTICK signals check_interrupt from its clock rather than having every
' statement scan for it. Busy loops (not PAUSE) so the per-statement check is
' what dispatches. Two ticks due together are both served; a tick that comes
' due while another's handler runs is served after its IRETURN.
' Interp-only until the VM dispatches interrupts (compiler-update-plan.md C1).
Dim integer a, b, c, d, k

' two ticks at once
SetTick 4, TA, 1
SetTick 6, TB, 2
t0 = Timer
Do While Timer - t0 < 120 : k = k + 1 : Loop
SetTick 0, TA, 1
SetTick 0, TB, 2
If a < 10 Then Error "tick 1 fired" + Str$(a) + " times in 120 ms"
If b < 6 Then Error "tick 2 fired" + Str$(b) + " times in 120 ms"
If a <= b Then Error "the faster tick fired no more often:" + Str$(a) + Str$(b)

' a tick that comes due while another's handler runs is served after IRETURN
' (TC takes 8 ms of every 20; TD's 3 ms period keeps coming due under it)
SetTick 20, TC, 3
SetTick 3, TD, 4
t0 = Timer
Do While Timer - t0 < 120 : k = k + 1 : Loop
SetTick 0, TC, 3
SetTick 0, TD, 4
If c < 3 Then Error "slow tick fired" + Str$(c) + " times in 120 ms"
If d < 15 Then Error "fast tick fired" + Str$(d) + " times in 120 ms beside a slow handler"
Print "settick signals ok"
End

Sub TA
  a = a + 1
End Sub
Sub TB
  b = b + 1
End Sub
Sub TC
  Local t1 = Timer
  c = c + 1
  Do While Timer - t1 < 8 : Loop
End Sub
Sub TD
  d = d + 1
End Sub
