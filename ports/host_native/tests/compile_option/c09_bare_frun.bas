' MODE: --interp
' EXPECT_OUTPUT: frun ok
' FRUN with no file name compiles the program in memory.
If MM.Info(Compile) = "VM" Then Print "frun ok" : End
FRun
