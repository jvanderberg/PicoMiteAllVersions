' MM.* names read the interpreter's values in every engine, with the
' interpreter's types: MM.VER is a float, MM.ErrMsg$ and MM.DEVICE$ strings.
v = MM.Ver
If v <= 0 Then Error "MM.Ver = " + Str$(v)
If v = Int(v) Then Error "MM.Ver is not a float: " + Str$(v)
d$ = MM.Device$
If Len(d$) = 0 Then Error "MM.Device$ is empty"
If MM.HRes <= 0 Or MM.VRes <= 0 Then Error "MM.HRes/VRes"
If MM.FontWidth <= 0 Or MM.FontHeight <= 0 Then Error "MM.FontWidth/Height"
On Error Skip
Error "first"
e1% = MM.Errno
m$ = MM.ErrMsg$
If e1% = 0 Then Error "MM.Errno is 0 after ERROR"
If Instr(m$, "first") = 0 Then Error "MM.ErrMsg$ = [" + m$ + "]"
On Error Clear
If MM.Errno <> 0 Then Error "MM.Errno after ON ERROR CLEAR: " + Str$(MM.Errno)
If MM.ErrMsg$ <> "" Then Error "MM.ErrMsg$ after ON ERROR CLEAR: " + MM.ErrMsg$
Print "MM.Device$ "; d$
Print "ok"
