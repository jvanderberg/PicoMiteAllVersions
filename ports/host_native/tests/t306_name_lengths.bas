' A name is at most 31 characters: a variable, label and SUB of 31 work, and
' a STATIC whose SUB and variable names come to 31 together
Dim integer abcdefghijklmnopqrstuvwxyz12345 = 1
GoTo abcdefghijklmnopqrstuvwxyz12345
Error "GOTO a 31-character label"
abcdefghijklmnopqrstuvwxyz12345:
If abcdefghijklmnopqrstuvwxyz12345 <> 1 Then Error "31-character variable"
abcdefghijklmnopqrstuvwxyz12345 = 0
sbcdefghijklmnopqrstuvwxyz12345
sbcdefghijklmnopqrstuvwxyz12345
If abcdefghijklmnopqrstuvwxyz12345 <> 2 Then Error "31-character SUB: " + Str$(abcdefghijklmnopqrstuvwxyz12345)
Print "ok"

Sub sbcdefghijklmnopqrstuvwxyz12345
  abcdefghijklmnopqrstuvwxyz12345 = abcdefghijklmnopqrstuvwxyz12345 + 1
  twentycharactersubxx
End Sub

Sub twentycharactersubxx
  Static integer klmnopqrstu
  klmnopqrstu = klmnopqrstu + 1
  If klmnopqrstu > 2 Then Error "STATIC of 20 + 11 characters: " + Str$(klmnopqrstu)
End Sub
