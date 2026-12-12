' FRUN in a program does not come back to it, as RUN does not: the VM leaves
' its program and FRUN's file runs (a nested FRUN once grew the C stack
' until the host crashed).
q$ = Chr$(34)
Open "t354b.bas" For Output As #1
Print #1, "Print " + q$ + "in t354b" + q$ + "; Len(" + q$ + "ab" + q$ + ")"
Print #1, "Kill " + q$ + "t354b.bas" + q$
Close #1
Print "before"
FRun "t354b"
Print "not here"
