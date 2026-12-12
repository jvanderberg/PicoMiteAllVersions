' LENGTH on string scalars and LOCAL ... LENGTH: every way of writing a
' string variable keeps to its length, as in the interpreter.
' Compare mode checks the engines agree.
Dim s$ Length 3, t$
n% = 4
Dim u$ Length n%
s$ = "abc" : t$ = "abcdefgh" : u$ = "wxyz"
On Error Skip : s$ = t$ : Print "move: "; MM.ErrMsg$; " "; s$
On Error Skip : s$ = s$ + "d" : Print "concat: "; MM.ErrMsg$; " "; s$
On Error Skip : u$ = u$ + "!" : Print "expr length: "; MM.ErrMsg$; " "; u$
Restore : On Error Skip : Read s$ : Print "read: "; MM.ErrMsg$; " "; s$
Data "toolong"
On Error Skip : Inc s$, "zz" : Print "inc: "; MM.ErrMsg$; " "; s$
Open "t327.txt" For Output As #1 : Print #1, "abcdef" : Print #1, "ab" : Close #1
Open "t327.txt" For Input As #1
On Error Skip : Line Input #1, s$ : Print "line input: "; MM.ErrMsg$; " "; s$
Line Input #1, s$ : Print "line input: "; s$
Close #1 : Kill "t327.txt"
SetIt s$, "ok" : Print "byref: "; s$
On Error Ignore : SetIt s$, "four" : Print "byref: "; MM.ErrMsg$; " "; s$ : On Error Abort
Locals
On Error Ignore : Bad 0 : Print "length 0: "; MM.ErrMsg$
Bad 256 : Print "length 256: "; MM.ErrMsg$ : On Error Abort
Print "done"

Sub SetIt(a$, v$)
  a$ = v$
End Sub

Sub Locals
  Local q$ Length 2 = "xy", r$(2) Length 3, w$
  Local INTEGER m = 5
  On Error Skip : q$ = "xyz" : Print "local: "; MM.ErrMsg$; " "; q$
  r$(1) = "abc" : On Error Skip : r$(2) = "abcd" : Print "local array: "; MM.ErrMsg$; " "; r$(1); "|"; r$(2); "|"
  w$ = String$(200, "w") : Print "plain local:"; Len(w$)
  SetIt q$, "ab" : Print "byref local: "; q$
  On Error Ignore : SetIt q$, "abc" : Print "byref local: "; MM.ErrMsg$; " "; q$ : On Error Abort
  On Error Skip : Inc q$, "!" : Print "local inc: "; MM.ErrMsg$; " "; q$
  On Error Ignore : Fill r$() : On Error Abort : Print "array param: "; r$(0); r$(1); r$(2)
End Sub

Sub Fill(x$())
  x$(0) = "pq"
  x$(2) = "toolong" : Print "array param: "; MM.ErrMsg$
End Sub

Sub Bad(k%)
  Local z$ Length k%
  Print "bad ran"
End Sub
