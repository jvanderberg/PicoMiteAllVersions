' GAP: C15 the VM does not enforce LENGTH on string scalars
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
Dim s$ Length 3
s$ = "abc"
On Error Skip 1
s$ = "abcdefgh"
e = MM.Errno
On Error Clear
On Error Abort
If e = 0 Then Error "assigning 8 chars to a LENGTH 3 string succeeded"
If s$ <> "abc" Then Error "s$ changed to " + s$
Print "ok"
