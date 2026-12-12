' RUN_ARGS: --interp
' WHILE on its own is not a statement (DO WHILE is). It reports
' "Unknown command" instead of running as a DO loop with no condition.
' Interp-only: the VM leaves MM.ErrMsg$ empty under ON ERROR (V1).
n = 0
On Error Ignore
While n < 3
m$ = MM.ErrMsg$
On Error Clear
On Error Abort
If Instr(m$, "Unknown command") = 0 Then Error "WHILE was accepted: [" + m$ + "]"
Print "while ok"
