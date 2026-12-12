' Built-in functions whose result type depends on their arguments (MATH,
' STR2BIN, CHOICE, EVAL, CALL) give the same value and type in every engine.
Print Choice(1, 2, 3)
Print Choice(0, 2.5, 3)
Print Choice(1, 2, 2.5)
Print Choice(0.5, 10, 20), Choice(-0.2, 1, 2), Choice(0.0, 1, 2)
Print Choice(1, "a", "b")
Print Choice(1, Choice(0, 1, 2.5), 7)
Print Eval("1+2")
Print Eval("1.5*2")
a$ = Eval(Chr$(34)+"hi"+Chr$(34))
Print a$
Print Str2bin(INT16, Chr$(1)+Chr$(2))
Print Str2bin(DOUBLE, Bin2str$(DOUBLE, 1.25))
Dim b(2)=(1,2,3)
Print Math(MEAN b()), Math(SUM b()), Math(MAX b())
Dim c%(2)=(4,5,6)
Print Math(SUM c%())
x% = Math(SUM b())
Print x%
Print Math(CRC8 c%())
z% = Math(C_CPLX 1, 2)
Print Math(C_REAL z%), Math(C_IMAG z%)
y = Choice(1, 7, 8) + 1
Print y
Print Call("Dbl", 4), Call("Nm$")
Function Dbl(n)
  Dbl = n * 2
End Function
Function Nm$()
  Nm$ = "nm"
End Function
