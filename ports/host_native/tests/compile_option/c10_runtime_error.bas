' EXPECT_COMPILE: VM
' EXPECT_ERROR: Division by zero
' A runtime error on the VM is reported and ends the program.
a = 0
Print 1 / a
Print "not reached"
