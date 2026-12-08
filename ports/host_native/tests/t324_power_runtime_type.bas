' Integer ^ integer with a variable exponent is an integer for an exponent
' >= 0 and a float for a negative one, as in the interpreter; the type then
' carries through arithmetic, comparison, PRINT, STR$ and assignment.
' Compare mode checks the engines agree.
e% = 62 : n% = -1
Print 2 ^ e%; "|"; Str$(2 ^ e%); "|"; 2 ^ n%; "|"; Str$(2 ^ n%)
a% = 3 ^ 39 : Print a%
b% = 3 ^ e% \ 7 : Print b%
c! = 2 ^ e% : Print c!
Print 2 ^ e% + 1; "|"; -(2 ^ e%); "|"; (2 ^ e%) * 2; "|"; 2 ^ e% - 1
Print 2 ^ e% > 2 ^ 61; 2 ^ e% = 4611686018427387904; 2 ^ e% + 1 <> 2 ^ e%
Print 2 ^ e% / 2; "|"; 2 ^ e% + 0.5; "|"; 2.5 ^ e%; "|"; 2 ^ (e% / 2)
Print (2 ^ n%) + 1; "|"; 2 ^ n% < 1; "|"; 2 ^ n% * 4
Print 2 ^ 2 ^ (e% \ 20); "|"; Not 2 ^ e%; "|"; 2 ^ e% And 7; "|"; 2 ^ (e% \ 20) Mod 3
Print 2 ^ e% >> 60; "|"; (2 ^ n%) << 1
x = 2 ^ e% : Print x
Dim d%(2) : d%(1) = 7 ^ 22 : Print d%(1)
For i% = -2 To 3 : Print 10 ^ i%; : Next : Print
p$ = Str$(10 ^ e% \ 6) : Print p$
