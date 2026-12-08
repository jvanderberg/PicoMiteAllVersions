' Number edge cases: -INF and NAN print by name, ABS and SGN take floats
' beyond 2^63, integer ^ by squaring, MAX/MIN do not clamp at 3.4e38.
n = -1e308 * 10
Print n; " "; Str$(n)
z = n - n
Print z
If Str$(n) <> "-INF" Then Error "-INF printed as " + Str$(n)
If Str$(z) <> "NAN" Then Error "NAN printed as " + Str$(z)
Print Abs(-1e20); Sgn(-1e20); Sgn(-3); Abs(-7); Sgn(0)
If Abs(-1e20) <> 1e20 Or Sgn(-1e20) <> -1 Then Error "ABS/SGN beyond 2^63"
Print Int(-2.5); Fix(-2.5); Cint(-2.5); Int(7); Int(2.5) * 2
If Int(-2.5) <> -3 Or Fix(-2.5) <> -2 Or Cint(-2.5) <> -3 Then Error "INT/FIX/CINT"
x% = 1
y% = x% ^ 4000000000
Print y%; 3 ^ 4; 2 ^ 62; 2 ^ -1
If 2 ^ 62 <> 4611686018427387904 Then Error "2 ^ 62"
Print Max(-1e300, -2e300); Min(1e300, 2e300); Max(3); Min(4, 2, 9); Max(1, 5, 3, 2)
If Max(-1e300, -2e300) <> -1e300 Then Error "MAX clamped"
If Min(4, 2, 9) <> 2 Then Error "MIN of three"
