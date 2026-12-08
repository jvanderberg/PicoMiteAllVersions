' RUN_ARGS: --interp
' ON ERROR SKIP 1 covers the next statement of the code that ran it; the
' statements of a FUNCTION that statement calls do not use the count up.
Function F(x)
  Local a = 1
  Local b = 2
  F = x + a + b
End Function
On Error Skip 1
y = F(1) + zz(1)
e% = MM.Errno
m$ = MM.ErrMsg$
On Error Clear
On Error Abort
If e% = 0 Then Error "the error in the statement was not skipped"
If Instr(m$, "ZZ") = 0 Then Error "MM.ErrMsg$ = [" + m$ + "]"
' a count left over when the FUNCTION returns goes on in its caller
On Error Skip 2
y = F(1)
w = 1 / 0
e% = MM.Errno
On Error Clear
On Error Abort
If y <> 4 Then Error "y =" + Str$(y)
If e% = 0 Then Error "the second skipped statement was not covered"
Print "ok"
