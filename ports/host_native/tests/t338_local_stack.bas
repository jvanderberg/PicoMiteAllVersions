' Locals live on a stack: a frame's locals are made on top of the caller's
' and freed newest first when it returns. Deep recursion repeated many times,
' a local hiding a caller's or a global of the same name, string and array
' locals freed on return, and errors ignored inside a SUB with locals.
Dim total%, r%, k%, after%
For r% = 1 To 200
  total% = total% + Deep%(30)
Next
Print "deep"; total%
a = 1
Outer
Print "a at the top"; a
For k% = 1 To 2000
  Strs k%
Next
Print "strings and arrays freed"
Shadow 3
Skipper
For k% = 1 To 300
  Skipper2
Next
Print "errors ignored in"; after%; " calls"
Function Deep%(n%)
  Local x%, y%, z%, s$
  x% = n% : y% = n% * 2 : z% = 1 : s$ = Str$(n%)
  If n% > 0 Then Deep% = Deep%(n% - 1) + z% Else Deep% = Val(s$)
End Function
Sub Outer
  Local a = 2
  Inner
  Print "outer a"; a
End Sub
Sub Inner
  Local a = 3, b = 4
  Print "inner a b"; a; b
End Sub
Sub Strs n%
  Local s$ = String$(200, "x"), arr%(50)
  arr%(50) = n%
End Sub
Sub Shadow n%
  Local v% = n% * 10
  If n% > 0 Then Shadow n% - 1
  Print "shadow"; n%; v%
End Sub
Sub Skipper
  Local keep% = 7
  On Error Ignore
  Thrower
  On Error Abort
  Local later% = 8
  Print "skipper"; keep%; later%
End Sub
Sub Skipper2
  Local keep% = 7, ks$ = "k"
  On Error Ignore
  Thrower
  On Error Abort
End Sub
Sub Thrower
  Local t% = 99, u$ = "u"
  Error "thrown"
  If t% = 99 Then after% = after% + 1
End Sub
