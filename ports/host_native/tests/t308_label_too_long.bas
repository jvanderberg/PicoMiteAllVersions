' EXPECT_BOTH_ERROR: Label too long
' A label of 32 characters is refused
GoTo abcdefghijklmnopqrstuvwxyz123456
Print "no"
abcdefghijklmnopqrstuvwxyz123456:
Print "l"
