' GAP: C5 an error skipped by ON ERROR resumes mid-expression in the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' The interpreter abandons the whole statement, so x keeps its old value.
a = 0
x = 0
On Error Ignore
x = 5 + 1 / a
On Error Clear
On Error Abort
If x <> 0 Then Error "skipped statement still assigned x =" + Str$(x)
Print "ok"
