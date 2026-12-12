' STR$ with format arguments formats as the interpreter does, errors included.
' Compare mode checks the engines agree.
x = 3.14159 : k% = 42
Print Str$(x, 0, 3); "|"; Str$(x, 8, 2); "|"; Str$(k%, 6); "|"; Str$(k%, 6, 2, "0"); "|"; Str$(-x, 3, 4, "*")
s$ = "v=" + Str$(x * 2, 1, 1) : Print s$
Print Str$(1e10, 3, -2); "|"; Str$(k%, 0, -3)
On Error Ignore
t$ = Str$(x, 200) : Print MM.ErrMsg$
t$ = Str$(x, 1, 2, "") : Print MM.ErrMsg$
Print "ok"
