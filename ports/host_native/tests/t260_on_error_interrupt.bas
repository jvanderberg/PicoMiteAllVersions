' RUN_ARGS: --interp
' An interrupt starts with a clear error state and returns the interrupted
' code its own ON ERROR mode and error state, IGNORE included.
' Interp-only until the VM dispatches interrupts (compiler-update-plan.md C1).
n = 0
On Error Ignore
Error "boom"
If MM.Errno = 0 Then Error "ON ERROR IGNORE did not catch the first error"
SetTick 5, T
Pause 50
SetTick 0, T
If n = 0 Then Error "SETTICK never fired"
If mode <> 0 Then Error "interrupt did not start with a clear error state"
If Instr(MM.ErrMsg$, "boom") = 0 Then Error "interrupt lost MM.ErrMsg$: " + MM.ErrMsg$
Error "again"
If Instr(MM.ErrMsg$, "again") = 0 Then Error "ON ERROR IGNORE lost across an interrupt"

On Error Clear
On Error Abort
Print "on error interrupt ok"
End

Sub T
  n = n + 1
  If MM.Errno <> 0 Then mode = 1
  On Error Ignore
End Sub
