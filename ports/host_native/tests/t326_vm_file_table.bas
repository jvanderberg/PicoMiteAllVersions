' The VM's PRINT # and LINE INPUT # share the interpreter's table of open
' files, and the other file commands run in the interpreter, so bridged
' file functions see the VM's files, paths and errors are the interpreter's,
' and each file keeps its own PRINT column.
' Compare mode checks the engines agree.
Option Base 0
Open "t326a.txt" For Output As #2
Print #2, "one"; Tab(8); "two", "three"
Print #2, 12; -3.5; "x";
Print #2, Pos
Close #2
Open "t326a.txt" For Append As #2
f% = 2
Print #f%, "four"
Close #f%
Open "t326a.txt" For Input As #3
Print Lof(#3); Eof(#3)
Line Input #3, a$ : Print "[" + a$ + "]"
Line Input #3, a$ : Print "[" + a$ + "]"
Input #3, n$ : Print "[" + n$ + "]"
Print Input$(3, #3); Loc(#3)
Seek #3, 1
Line Input #3, a$ : Print "[" + a$ + "]"
Do While Not Eof(#3) : Line Input #3, a$ : Loop
Print "[" + a$ + "]"
Close #3
Print "console"; Tab(12); "x"
Copy "t326a.txt" To "t326b.txt"
Rename "t326b.txt" As "t326c.txt"
Open "t326c.txt" For Input As #1 : Print Lof(#1) : Close #1
Mkdir "t326d"
Chdir "t326d"
Open "inner.txt" For Output As #1 : Print #1, "in" : Close #1
Chdir ".."
Open "t326d/inner.txt" For Input As #1 : Line Input #1, a$ : Close #1 : Print a$
Kill "t326d/inner.txt"
Rmdir "t326d"
Kill "t326a.txt" : Kill "t326c.txt"
Print #0, "to the console"
On Error Skip
Print #4, "x"
Print MM.ErrMsg$
On Error Skip
Close #4
Print MM.ErrMsg$
On Error Skip
Open "t326a.txt" For Input As #1
Print MM.ErrMsg$
On Error Skip
Print #99, "x"
Print MM.ErrMsg$
Print "done"
