' EXPECT_COMPILE: TEXT: interrupt (PLAY)
' A command given a SUB name as an argument may arm an interrupt with it,
' even in a branch that never runs.
If 0 Then Play Tone 440, 440, 100, Done
Print "ok"
End

Sub Done
End Sub
