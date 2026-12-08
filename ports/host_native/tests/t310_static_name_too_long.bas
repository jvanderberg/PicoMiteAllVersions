' EXPECT_BOTH_ERROR: Variable name too long
' A STATIC whose SUB and variable names come to 32 characters is refused
Sub twentycharactersubxx
  Static integer klmnopqrstuv
  klmnopqrstuv = 1
End Sub
twentycharactersubxx
