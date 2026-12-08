' An assignment's '=' is the one after the variable or the closing bracket,
' not a comparison inside its indices or arguments.
Dim a(3)
k = 1
a(Choice(k = 1, 1, 2)) = 5
a(Choice(k = 2, 1, 2)) = 7
Print a(1); a(2)
s$ = "Hello"
Mid$(s$, Choice(k = 1, 1, 2), 1) = "J"
Print s$
x = 2 = 2
Print x
s$ = "Hello"
Byte(s$, Choice(k = 1, 1, 2)) = 74
b% = 0
Bit(b%, Choice(k = 1, 1, 2)) = 1
Print s$; b%
If a(1) <> 5 Or a(2) <> 7 Then Error "array assignment"
If s$ <> "Jello" Or b% <> 2 Then Error "BYTE/BIT assignment"
If x <> 1 Then Error "x = 2 = 2"
