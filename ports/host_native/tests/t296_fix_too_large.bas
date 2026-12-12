' EXPECT_BOTH_ERROR: Number too large
' FIX of a value beyond 2^63 is an error, not -9223372036854775808
Print Fix(-1e30)
