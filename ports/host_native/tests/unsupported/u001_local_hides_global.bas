' EXPECT_ERROR: LOCAL i% hides used global
' The VM resolves a name where it is compiled, so a use of the global before
' a LOCAL of that name, which runs again after the LOCAL (here the loop's
' condition), cannot follow the interpreter to the local: the SUB is refused.
Dim i%
Shadow
Sub Shadow
  Local m%
  i% = 0 : m% = 0
  Do While i% < 3
    m% = m% + 1
    If m% = 1 Then Local i% = 9
    If m% > 5 Then Exit Do
  Loop
  Print "local hides the global"; m%
End Sub
