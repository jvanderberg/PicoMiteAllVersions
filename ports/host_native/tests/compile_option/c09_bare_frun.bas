' MODE: --interp
' EXPECT_OUTPUT: frun ok
' FRUN with no file name compiles the program in memory.
If Left$(MM.Info(Compile), 2) = "VM" Then Print "frun ok" : End
FRun
