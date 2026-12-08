' EXPECT_BOTH_ERROR: Too many nested SUB/FUN
' EXPECT_ERROR_LINE: 4
' Unbounded recursion is reported on the SUB's own line.
Sub R(n)
  R n + 1
End Sub
R 1
