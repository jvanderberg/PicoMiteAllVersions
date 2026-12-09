' EXPECT_COMPILE: VM: 66% compiled, line 6: Bin2str$
' EXPECT_OUTPUT: VM: 66% compiled, line 6: Bin2str$
' MM.INFO(COMPILE) says how much of the program is compiled and names the
' first statement the interpreter runs, and why. Asking does not count.
x = 1
Print Bin2Str$(INT8, 1) = Chr$(1)
Print MM.Info(Compile)
