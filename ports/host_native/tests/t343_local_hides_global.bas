' RUN_ARGS: --interp
' A LOCAL made inside a loop hides the global of that name from then on: the
' loop's condition, read again after it, reads the local, and the DO fast
' path gives way to it. (The VM refuses this SUB: tests/unsupported/u001.)
Dim i%
Shadow
Print "global"; i%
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
