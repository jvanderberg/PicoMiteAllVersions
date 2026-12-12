' RUN_ARGS: --interp
' An integer subscript beyond 32 bits is out of bounds; it does not wrap
' to a small index (a(4294967297) read a(1))
Dim a(3)
a(1) = 7
On Error Skip 1
v = a(4294967297)
m$ = MM.ErrMsg$
On Error Clear
On Error Abort
If Instr(m$, "Index out of bounds") = 0 Then Error "MM.ErrMsg$ = [" + m$ + "]"
Print "ok"
