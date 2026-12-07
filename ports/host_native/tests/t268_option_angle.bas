' OPTION ANGLE DEGREES applies to the VM's trig functions as to the
' interpreter's; whole degrees read the exact sine table.
Option Angle Degrees
If Sin(90) <> 1 Or Cos(180) <> -1 Or Sin(30) <> 0.5 Then Error "SIN/COS degrees"
If Abs(Tan(45) - 1) > 1e-9 Then Error "TAN(45)"
If Abs(Atn(1) - 45) > 1e-9 Then Error "ATN(1) =" + Str$(Atn(1))
If Abs(ASin(1) - 90) > 1e-9 Or Abs(ACos(0) - 90) > 1e-9 Then Error "ASIN/ACOS degrees"
If Abs(Atan2(1, 1) - 45) > 1e-4 Then Error "ATAN2 degrees"
x = 30.5
If Abs(Sin(x) - Sin(x * Pi / 180 * 180 / Pi)) > 1e-12 Then Error "fractional degrees"
Option Angle Radians
If Abs(Sin(Pi / 2) - 1) > 1e-12 Then Error "SIN radians"
Print Sin(90); Cos(0); Int(Atn(1) * 1e6)
