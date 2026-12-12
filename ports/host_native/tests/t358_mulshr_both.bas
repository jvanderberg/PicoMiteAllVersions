' MULSHR(a, b, bits) is (a * b) >> bits with a 128-bit product, rounding
' toward zero, in the interpreter as on the VM.
Option Explicit
Dim i%, s%
Print MulShr(3, 5, 0); MulShr(7, 9, 1); MulShr(-7, 9, 1); MulShr(7, -9, 1); MulShr(-7, -9, 1)
Print MulShr(1073741824, 1073741824, 30); MulShr(-1073741824, 536870912, 29)
' the product overflows 64 bits; the result does not
Print MulShr(1099511627776, 1099511627776, 40); MulShr(&H7FFFFFFFFFFF, 3, 46)
' float arguments are rounded to integers first
Print MulShr(2.5, 4, 1); MulShr(-2.5, 4.4, 2)
' in an expression, as a statement's value, and in a loop
s% = 0
For i% = 1 To 10
  s% = s% + MulShr(i% * 65536, 98304, 16)
Next
Print s%; MulShr(MulShr(3 << 20, 5 << 20, 20), 1 << 20, 20) >> 20
