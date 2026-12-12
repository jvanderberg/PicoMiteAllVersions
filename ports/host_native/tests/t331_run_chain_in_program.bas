' RUN and CHAIN inside a program. The VM leaves its program first, and
' whatever started it loads and starts the next one: RUN afresh with its
' command line, CHAIN keeping the variables and arrays.
' Compare mode checks the engines agree.
q$ = Chr$(34)
Open "t331b.bas" For Output As #1
Print #1, "Print " + q$ + "b:" + q$ + "; MM.CMDLINE$; n; Len(k$)"
Print #1, "Dim q(3) : q(2) = 7 : t$ = " + q$ + "kept" + q$ + " : n = n + 1"
Print #1, "Chain " + q$ + "t331c.bas" + q$ + ", " + q$ + "to c" + q$
Print #1, "Print " + q$ + "not reached in b" + q$
Close #1
Open "t331c.bas" For Output As #1
Print #1, "Print " + q$ + "c:" + q$ + "; MM.CMDLINE$; n; q(2); t$"
Print #1, "Kill " + q$ + "t331b.bas" + q$ + " : Kill " + q$ + "t331c.bas" + q$
Print #1, "Print " + q$ + "done" + q$
Close #1
n = 5 : k$ = "gone"
Print "a:"; n
Run "t331b.bas", "to b"
Print "not reached in a"
