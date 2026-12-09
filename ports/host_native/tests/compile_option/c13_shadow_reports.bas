' MODE: --run-shadow --shadow-skew
' EXPECT_OUTPUT: SHADOW: compiled 4, text 3
' EXPECT_OUTPUT: SHADOW: compiled 1.75, text 1.5
' EXPECT_OUTPUT: SHADOW: compiled "abc!", text "abc"
' EXPECT_OUTPUT: SHADOW: condition compiled 0, text 1
' EXPECT_OUTPUT: unchecked 7
' How OPTION COMPILE SHADOW reports a value the VM and the interpreter
' disagree on: --shadow-skew changes each compiled value before its check.
' The error is an ordinary one, which ON ERROR SKIP passes over.
On Error Skip 1
a% = 1 + 2
Print MM.ErrMsg$
On Error Skip 1
b! = 1.5 * 1
Print MM.ErrMsg$
On Error Skip 1
s$ = "ab" + "c"
Print MM.ErrMsg$
On Error Skip 1
If 1 + 1 = 2 Then Print "not here"
Print MM.ErrMsg$
' a literal, and a value with a call the interpreter would make again, are not checked
c% = 7
r = Rnd
Print "unchecked"; c%
