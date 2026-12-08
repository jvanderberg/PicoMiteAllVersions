' EXPECT_BOTH_ERROR: Unexpected text
' A SUB called with its arguments in brackets ends at the closing bracket:
' MySub (a-b)\8-1 is refused, not run as MySub (a-b).
Sub MySub(x)
  Print "x="; x
End Sub
a = 10 : b = 2
MySub (a-b)
MySub (a-b)\8-1
