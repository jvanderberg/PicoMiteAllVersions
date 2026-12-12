' Interrupts are taken between statements in every kind of loop and in PAUSE,
' by SUB, label and line number handlers, and leave the interrupted code's
' variables, expression and error state as they were.
Dim integer n, m, k, inner
Dim r$ = ""

' a label handler, ended by IRETURN, in a FOR loop
n = 0
SetTick 3, Lbl
t0 = Timer
For i = 1 To 100000000
  If Timer - t0 > 60 Then Exit For
Next
SetTick 0, Lbl
If n < 5 Then r$ = r$ + "[label" + Str$(n) + "]"

' a numbered line handler, in a DO ... LOOP UNTIL
m = 0
SetTick 3, 9000
t0 = Timer
Do : k = k + 1 : Loop Until Timer - t0 >= 60
SetTick 0, 9000
If m < 5 Then r$ = r$ + "[line" + Str$(m) + "]"

' a SUB handler in a loop made with GOTO, and the SUB called as a SUB
n = 0
SetTick 3, Tk
t0 = Timer
Again:
If Timer - t0 < 60 Then GoTo Again
SetTick 0, Tk
If n < 5 Then r$ = r$ + "[goto" + Str$(n) + "]"
n = 0 : Tk : If n <> 1 Then r$ = r$ + "[call" + Str$(n) + "]"

' in a FUNCTION's loop, while the caller's expression waits for it
n = 0
SetTick 3, Tk
x = 1000 + WaitN(5) * 2
SetTick 0, Tk
If x <> 1010 Then r$ = r$ + "[expr" + Str$(x) + "]"

' in PAUSE: the pause still takes its own time, counted from when it began
n = 0
SetTick 10, Slow
t0 = Timer
Pause 80
d = Timer - t0
SetTick 0, Slow
If n < 3 Then r$ = r$ + "[pause n" + Str$(n) + "]"
If d < 78 Or d > 120 Then r$ = r$ + "[pause took" + Str$(d) + "]"

' IRETURN in the handler SUB ends it; a PAUSE in a handler is not broken into
n = 0 : inner = 0
SetTick 3, Early
t0 = Timer
Do While Timer - t0 < 60 : Loop
SetTick 0, Early
If n < 3 Then r$ = r$ + "[early" + Str$(n) + "]"
If inner <> 0 Then r$ = r$ + "[ran past IRETURN]"

' IRETURN outside an interrupt
On Error Skip
IReturn
If MM.Errno = 0 Or Instr(MM.ErrMsg$, "Not in interrupt") = 0 Then r$ = r$ + "[iret " + MM.ErrMsg$ + "]"

If r$ <> "" Then Error r$
Print "ok"
End

Lbl:
  n = n + 1
  IReturn

9000 m = m + 1 : IReturn

Sub Tk
  Local q = 7
  n = n + 1
  q = q * 2
End Sub

Function WaitN(c)
  Do While n < c : Loop
  WaitN = c
End Function

Sub Slow
  n = n + 1
  Pause 3
End Sub

Sub Early
  n = n + 1
  If n > 0 Then IReturn
  inner = inner + 1
End Sub
