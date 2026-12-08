' GAP: V3 whole-array assignment silently copies nothing in the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' The interpreter rejects d%() = c%() with "Dimensions"; the VM must
' report an error too rather than leave d%() unchanged.
Dim c%(3), d%(3)
c%(2) = 9
On Error Ignore
d%() = c%()
e = MM.Errno
On Error Clear
On Error Abort
If e = 0 And d%(2) <> 9 Then Error "d%() = c%() copied nothing and reported no error"
Print "ok"
