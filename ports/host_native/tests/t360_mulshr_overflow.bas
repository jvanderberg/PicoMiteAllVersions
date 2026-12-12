' EXPECT_BOTH_ERROR: Integer overflow
' EXPECT_ERROR_LINE: 4
' A result past 64 bits is an error.
Print MulShr(&H4000000000000000, 4, 0)
