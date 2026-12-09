' A statement the compiler cannot compile is run by the interpreter: one that
' never runs does not stop the program, and one that runs fails as it does
' there. What the compiler had made of the statement is taken back.
Dim n% = 3
Print "start"
If n% = 0 Then
  a$ = 5
  n% = Len(n%)
EndIf
Sub Never(k%)
  Local s$ = "loc"
  If k% > 0 Then Exit Sub
  s$ = Len(k%)
End Sub
Never 1
Print "after Never"
On Error Skip
nv = Len(5)
Print "nv"; nv; MM.Errno <> 0
' a FUNCTION defined further on, and a new string, in a statement taken back
On Error Skip
r = Later(1) + Len("new string")+ Len(7)
Print "r"; r; Later(2); " "; "new string"
On Error Skip
Print Field$("a,b", 2, 3)
Print "field"; MM.Errno <> 0
If n% = 3 Then Print "one-line" Else q$ = Val(1)
Print "end"
Function Later(v)
  Later = v * 10
End Function
