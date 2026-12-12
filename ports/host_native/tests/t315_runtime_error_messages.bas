' Runtime errors carry the interpreter's wording in every engine.
Dim a(10), b%(3)
Dim r$ = ""
z = 0
i = -1
Sub Expect(want$)
  If MM.ErrMsg$ <> want$ Then r$ = r$ + "[" + want$ + "] got [" + MM.ErrMsg$ + "] "
End Sub
On Error Ignore
x = 5 / z : Expect "Divide by zero"
q% = 5 \ z : Expect "Divide by zero"
q% = 5 Mod z : Expect "Divide by zero"
x = a(11) : Expect "Index out of bounds"
a(11) = 1 : Expect "Index out of bounds"
x = a(i) : Expect "Dimensions"
x = a(1, 2) : Expect "Array dimensions"
b%() = a() : Expect "Dimensions"
x = Sqr(-1) : Expect "Negative argument"
x = Log(z) : Expect "Divide by zero"
x = Log(-1) : Expect "Negative argument"
s$ = String$(300, "a") : Expect "300 is invalid (valid is 0 to 255)"
s$ = String$(5, 300) : Expect "Argument value: 300"
s$ = Space$(-1) : Expect "-1 is invalid (valid is 0 to 255)"
Return : Expect "Nothing to return to"
On Error Abort
If r$ <> "" Then Error r$
Print "ok"
