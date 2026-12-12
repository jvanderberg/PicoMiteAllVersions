' DO WHILE/UNTIL and LOOP WHILE/UNTIL conditions of the form "var OP number"
' or "number OP var": every operator, both forms, integer and float sides,
' hex and exponent literals, ERASE inside the loop, a BYREF parameter, and
' integers too far apart to subtract.
Dim i%, n%, f, big%
i% = 0 : n% = 0
Do While i% < 10 : i% = i% + 1 : n% = n% + 1 : Loop
Print "while <"; n%
i% = 0 : n% = 0
Do Until i% >= 7 : i% = i% + 1 : n% = n% + 1 : Loop
Print "until >="; n%
i% = 0 : n% = 0
Do : i% = i% + 1 : n% = n% + 1 : Loop While i% <= 4
Print "loop while <="; n%
i% = 10 : n% = 0
Do : i% = i% - 1 : n% = n% + 1 : Loop Until i% = 3
Print "loop until ="; n%
i% = 0 : n% = 0
Do While 5 > i% : i% = i% + 1 : n% = n% + 1 : Loop
Print "number first >"; n%
i% = 0 : n% = 0
Do While i% <> &H0C : i% = i% + 1 : n% = n% + 1 : Loop
Print "hex <>"; n%
f = 0 : n% = 0
Do While f < 2.5 : f = f + 0.5 : n% = n% + 1 : Loop
Print "float var, float limit"; n%
i% = 0 : n% = 0
Do While i% < 2.5 : i% = i% + 1 : n% = n% + 1 : Loop
Print "int var, float limit"; n%
f = 0 : n% = 0
Do While f <= 1E1 : f = f + 2 : n% = n% + 1 : Loop
Print "exponent"; n%
big% = -4611686018427387904 : n% = 0
Do While big% < 4611686018427387904 : big% = 4611686018427387904 : n% = n% + 1 : Loop
Print "far apart"; n%
Print "compare"; (-4611686018427387904 < 4611686018427387904); (4611686018427387904 > -4611686018427387904)
Dim e%
e% = 0 : n% = 0
Do While e% < 3
  n% = n% + 1
  If n% = 2 Then Erase e% : Dim e% = 5
Loop
Print "erase in the loop"; n%
Dim k% = 0
Counter k%
Print "byref"; k%
Sub Counter c%
  Do While c% < 4 : c% = c% + 1 : Loop
End Sub
