' EXPECT_BOTH_ERROR: String length
' STR2BIN reads at most eight bytes.
x% = Str2bin(INT64, String$(200, "x"))
Print x%
