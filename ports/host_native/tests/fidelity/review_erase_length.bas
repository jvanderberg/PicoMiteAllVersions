' GAP: erase_length
' STATUS: fixed
' FIX: branch review regressions
Dim a$ Length 4
a$="one"
Erase a$
Dim a$
a$="123456"
If a$<>"123456" Then Error "old string limit"
Erase a$
Dim a$ Length 2
a$="ab"
On Error Skip
a$="abc"
blocked%=MM.Errno
On Error Clear
On Error Abort
If blocked%=0 Then Error "missing new limit"
Clear
Dim a$
a$="after clear"
If a$<>"after clear" Then Error "stale CLEAR limit"
Print "ok"
