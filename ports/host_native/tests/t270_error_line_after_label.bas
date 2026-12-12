' EXPECT_BOTH_ERROR: boom
' EXPECT_ERROR_LINE: 7
' A label line must not shift the line number an error reports, whatever
' the label's length.
L:
Error_Here_Is_A_Long_Label:
Error "boom"
