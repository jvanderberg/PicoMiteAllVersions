' MODE: --run-shadow --shadow-skew
' EXPECT_OUTPUT: SHADOW: compiled 16, text 15
' OPTION COMPILE SHADOW checks a value holding MULSHR: the interpreter has
' it too. --shadow-skew changes the compiled value before its check.
On Error Skip 1
a% = MulShr(3, 10, 1)
Print MM.ErrMsg$
