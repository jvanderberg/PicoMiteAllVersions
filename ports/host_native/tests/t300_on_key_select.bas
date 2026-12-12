' RUN_ARGS: --interp --keys-after-ms 50 aQb
' ON KEY k, sub: key k goes to the interrupt as it arrives, whether or not
' the program is reading keys; other keys stay in the input.
On Key 81, GotQ
t = Timer
Do While hits = 0 And Timer - t < 2000
Loop
If hits <> 1 Then Error "ON KEY 81 fired" + Str$(hits) + " times"
k$ = Inkey$ + Inkey$ + Inkey$
If k$ <> "ab" Then Error "the other keys: [" + k$ + "]"
On Key 0, 0
Print "ok"

Sub GotQ
  hits = hits + 1
End Sub
