' A string array element passed to a SUB or FUNCTION is passed by reference:
' the callee's writes, its own or ones the interpreter makes for it, land in
' the element, and the element's LENGTH applies.
Dim r$ = ""
Sub Add(x$, t$)
  x$ = x$ + t$
End Sub
Sub AddX(x$, t$)
  Execute "x$ = x$ + t$"
End Sub
Sub Pass(x$)
  Add x$, "p"
End Sub
Function Twice$(x$)
  x$ = x$ + x$
  Twice$ = x$
End Function
Sub Check(got$, want$)
  If got$ <> want$ Then r$ = r$ + "[" + got$ + " <> " + want$ + "]"
End Sub
Sub Locals
  Local a$(3), b$(1, 1) Length 4
  a$(0) = "z" : a$(2) = "a"
  Add a$(2), "b" : AddX a$(2), "c" : Pass a$(2)
  Check a$(2), "abcp" : Check a$(0), "z" : Check a$(1), "" : Check a$(3), ""
  b$(1, 0) = "q"
  Add b$(1, 0), "rs" : Check b$(1, 0), "qrs"
  On Error Ignore
  Add b$(1, 0), "tu"
  If MM.Errno = 0 Then r$ = r$ + "[LENGTH not kept]"
  On Error Abort
  Check b$(1, 0), "qrs"
End Sub
Dim g$(4), h$(2) Length 2
g$(1) = "x" : g$(0) = "keep"
For i = 1 To 50 : Add g$(1), "y" : Next
Check Str$(Len(g$(1))), "51" : Check g$(0), "keep"
AddX g$(3), "e" : Check g$(3), "e"
Check Twice$(g$(3)), "ee" : Check g$(3), "ee"
Pass g$(4) : Check g$(4), "p"
Locals
Add h$(1), "ab" : Check h$(1), "ab"
On Error Ignore
AddX h$(1), "c"
If MM.Errno = 0 Then r$ = r$ + "[bridged LENGTH not kept]"
On Error Abort
Check h$(1), "ab"
If r$ <> "" Then Error r$
Print "ok"
