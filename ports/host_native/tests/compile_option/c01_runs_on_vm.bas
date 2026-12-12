' EXPECT_COMPILE: VM
' RUN under OPTION COMPILE ON runs a program that compiles on the VM.
If MM.Info(Compile) <> "VM" Then Error "MM.INFO(COMPILE) = " + MM.Info(Compile)
s = 0
For i = 1 To 10 : s = s + i : Next
If s <> 55 Then Error "sum" + Str$(s)
Print "ok"
