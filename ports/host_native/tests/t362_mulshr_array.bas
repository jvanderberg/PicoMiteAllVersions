' An array named MulShr is indexed, not taken for the built-in, in both
' engines.
Dim MulShr(4, 4, 4)
MulShr(3, 4, 1) = 42
Print MulShr(3, 4, 1); MulShr(0, 0, 0)
Sub ShowLocal
  Local MulShr%(2, 2, 2)
  MulShr%(1, 2, 1) = 7
  Print MulShr%(1, 2, 1)
End Sub
ShowLocal
