' The string functions share one implementation between the interpreter and
' the VM. Each line checks an edge where the two used to differ: VAL's
' &H/&O/&B forms and its integer results, INSTR's start, STRING$ with a
' string, the width of HEX$/OCT$/BIN$, and characters above 127 in program
' text, which both engines read as 7-bit.
Print Val("&HFF"); Val("&O17"); Val("&B101"); Val("&Hff"); Val("&X1")
Print Val("9007199254740993"); Val("12"); Val("1.5"); Val("1e3"); Val("  42"); Val("-7"); Val(""); Val("abc")
a% = Val("9007199254740993") : Print a%
x = Val("2") * 3 : y% = Val("7") : z = -Val("&HF")
Print x; y%; z; Val("3") \ 2; Val("1.5") + 1; Val("4") ^ 2; Val("3") / 2
Print Instr(0, "abc", "a"); Instr(1, "abc", "c"); Instr(3, "abc", "c"); Instr(4, "abc", "c"); Instr("abc", ""); Instr("", "")
Print Instr(2, "aXbX", "X"); Instr(3, "aXbX", "X"); Instr(255, "abc", "c")
Print "[" + Str$(1.5) + "][" + Str$(-2) + "][" + Str$(1e20) + "][" + Str$(0.000001) + "][" + Str$(2^3) + "][" + Str$(2^0.5) + "]"
Print UCase$("abcXYZ1"), LCase$("ABCxyz")
Print Mid$("hello", 2), Mid$("hello", 2, 2), Mid$("hello", 6), "[" + Mid$("hello", 2, 0) + "]"
Print Left$("hello", 3), Right$("hello", 3), Left$("hi", 9), Right$("hi", 9), "[" + Left$("hi", 0) + Right$("hi", 0) + "]"
Print Len(Space$(5)), String$(3, "xy"), String$(2, 65), String$(2, 66.4), Len(String$(0, "q"))
Print Hex$(255, 4), Oct$(8, 5), Bin$(5, 8), Hex$(255, 0), Hex$(-1, 2), Hex$(0), Bin$(-5)
Print Asc(Chr$(200)); Asc(Chr$(0)); Len(Chr$(0))
t$ = "é	x"
Print Asc(t$); Asc(Mid$(t$, 2)); Asc(Mid$(t$, 3)); Len(t$)
b$ = UCase$(Chr$(195) + Chr$(169) + Chr$(225))
Print Asc(b$); Asc(Mid$(b$, 2)); Asc(Mid$(b$, 3))
On Error Skip
Print String$(3, "")
Print "err:"; MM.Errno; " "; MM.ErrMsg$
On Error Skip
Print Instr(300, "abc", "a")
Print "err:"; MM.Errno; " "; MM.ErrMsg$
On Error Skip
Print Hex$(1, 256)
Print "err:"; MM.Errno; " "; MM.ErrMsg$
If Val("&HFF") <> 255 Or Val("&O17") <> 15 Or Val("&B101") <> 5 Then Error "VAL &H/&O/&B"
If a% <> 9007199254740993 Then Error "VAL integer precision"
If Instr(0, "abc", "a") <> 1 Or Instr(2, "aXbX", "X") <> 2 Then Error "INSTR start"
If Hex$(255, 4) <> "00FF" Or Bin$(5, 8) <> "00000101" Then Error "HEX$/BIN$ width"
If Asc(t$) <> 67 Or Asc(Mid$(t$, 3)) <> 32 Then Error "7-bit program text"
Print "ok"
