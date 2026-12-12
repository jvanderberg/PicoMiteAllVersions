' A program's own FUNCTION MulShr is the one called, in both engines.
Dim a%
a% = MulShr(3, 4, 1)
Print a%
Function MulShr(x, y, z)
  MulShr = x * 100 + y * 10 + z
End Function
