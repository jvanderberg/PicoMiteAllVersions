' EXPECT_BOTH_ERROR: String too long
' FORMAT$ rejects a result longer than a string can hold.
Print Format$(1, String$(200, "x") + "%250f")
