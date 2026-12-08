' GAP: V1 MM.ErrMsg$ and MM.Errno are not set under ON ERROR in the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
On Error Ignore
Error "plain"
m$ = MM.ErrMsg$
e1 = MM.Errno
x = 1 / 0
e2 = MM.Errno
On Error Clear
On Error Abort
If Instr(m$, "plain") = 0 Then Error "MM.ErrMsg$ = [" + m$ + "]"
If e1 = 0 Then Error "MM.Errno is 0 after ERROR"
If e2 = 0 Then Error "MM.Errno is 0 after divide by zero"
Print "ok"
