' EXPECT_BOTH_ERROR: Number too large
' INT of a value beyond 2^63 is an error, not 9223372036854775807
Print Int(1e10)
Print Int(1e30)
