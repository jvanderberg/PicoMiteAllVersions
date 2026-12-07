' String and array helpers stay inside their buffers at the edges of their
' ranges and give the interpreter's results.
Dim la%(1)
Dim nx%(1)
nx%(0) = 77
LongString Load la%(), 1000, "abc"
Print LLen(la%()), nx%(0)

Dim a%(4), b%(4)
LongString Append a%(), "hello world"
LongString Mid b%(), a%(), 3, 2147483647
Print LGetStr$(b%(), 1, LLen(b%()))

Dim l%(100)
LongString Append l%(), String$(200, "a")
LongString Append l%(), String$(200, "b")
s$ = LGetStr$(l%(), 1, 255)
Print Len(s$), Mid$(s$, 199, 4)

Dim c%(20)
LongString Append c%(), "abcabc"
n = 0
Print LInstr(c%(), "b", -7, n), n
Print LInstr(c%(), "b", 3), LInstr(c%(), "c", 99)
Print LInstr(c%(), "ca", 2, n), n
Print LInstr(c%(), "c[a-z]", 1, n), n
Print LInstr(c%(), "ca", 50, n), n
Print Instr(1, "hello 123 x", "[0-9][0-9]*", n), n

Print Str2bin(INT64, Bin2str$(INT64, 12345))
Print Format$(3.14159, "pi=%6.3f!")

i$ = "hello"
o$ = ""
r = Math(BASE64 ENCODE i$, o$)
Print r, o$
r = Math(BASE64 DECODE o$, i$)
Print r, i$

Dim m(1, 1) = (10, 20, 30, 40)
Print Math(CHI m())
Execute "runs = 5"
Print runs
