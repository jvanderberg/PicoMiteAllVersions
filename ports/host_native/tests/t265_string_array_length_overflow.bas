' EXPECT_BOTH_ERROR: String too long
' Storing more than LENGTH characters in a string-array element is an error
' in both engines; the VM must not write past the element.
Dim s$(3) Length 4
s$(1) = "abcd"
s$(1) = "abcde"
Print "not reached"
