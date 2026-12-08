' Built-in functions range-check their arguments as the interpreter does,
' and a call with more arguments than parameters is an error.
Dim r$ = ""
s$ = "abcdef"
z = 0 : m = -1 : big = 300 : huge = 1e30
Function F(a)
  F = a
End Function
Sub P(a)
End Sub
Sub Expect(want$)
  If MM.ErrMsg$ <> want$ Then r$ = r$ + "[" + want$ + "] got [" + MM.ErrMsg$ + "] "
End Sub
On Error Ignore
t$ = Mid$(s$, z) : Expect "0 is invalid (valid is 1 to 255)"
t$ = Mid$(s$, m) : Expect "-1 is invalid (valid is 1 to 255)"
t$ = Mid$(s$, big) : Expect "300 is invalid (valid is 1 to 255)"
t$ = Mid$(s$, 2, m) : Expect "-1 is invalid (valid is 0 to 255)"
t$ = Mid$(s$, 2, big) : Expect "300 is invalid (valid is 0 to 255)"
t$ = Mid$(s$, z, big) : Expect "300 is invalid (valid is 0 to 255)"
t$ = Left$(s$, m) : Expect "-1 is invalid (valid is 0 to 255)"
t$ = Left$(s$, big) : Expect "300 is invalid (valid is 0 to 255)"
t$ = Right$(s$, m) : Expect "-1 is invalid (valid is 0 to 255)"
t$ = Right$(s$, big) : Expect "300 is invalid (valid is 0 to 255)"
t$ = Chr$(big) : Expect "300 is invalid (valid is 0 to 255)"
t$ = Chr$(m) : Expect "-1 is invalid (valid is 0 to 255)"
t$ = Field$("a,b", z, ",") : Expect "0 is invalid (valid is 1 to 255)"
t$ = Field$("a,b", big, ",") : Expect "300 is invalid (valid is 1 to 255)"
q% = CInt(huge) : Expect "Number too large"
q% = huge : Expect "Number too large"
t$ = Left$(s$, huge) : Expect "Number too large"
x = F(1, 2) : Expect "Argument list"
P 1, 2 : Expect "Argument list"
On Error Abort
' Mid$ at the edges, and rounding past 2^52 truncates.
If Mid$(s$, 6) <> "f" Or Mid$(s$, 7) <> "" Or Mid$(s$, 2, 0) <> "" Then r$ = r$ + "[mid edges] "
If Left$(s$, 255) <> s$ Or Right$(s$, 0) <> "" Then r$ = r$ + "[left/right edges] "
x = 4503599627370497.0 : q% = x
If q% <> 4503599627370497 Then r$ = r$ + "[2^52 rounding " + Str$(q%) + "] "
y = 2.5 : q% = y
If q% <> 3 Then r$ = r$ + "[round half " + Str$(q%) + "] "
If r$ <> "" Then Error r$
Print "ok"
