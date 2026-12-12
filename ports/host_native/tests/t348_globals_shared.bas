' The VM's globals are the interpreter's variables: a bridged statement
' reads and writes them in place, and a variable exists from the program's
' first use of it, as in the interpreter.
Dim r$ = ""
x = 1 : n% = 2 : s$ = "a"
Execute "x = x + 10"
Execute "n% = n% * 3"
Execute "s$ = s$ + " + Chr$(34) + "b" + Chr$(34)
If x <> 11 Or n% <> 6 Or s$ <> "ab" Then r$ = r$ + "[shared]"
Execute "made = 7"
If made <> 7 Then r$ = r$ + "[made " + Str$(made) + "]"

' ERASE of a scalar: it is new again at its next use
Execute "Erase x"
If x <> 0 Then r$ = r$ + "[erased " + Str$(x) + "]"
x = 5
Execute "x = x * 2"
If x <> 10 Then r$ = r$ + "[after erase " + Str$(x) + "]"

' a LENGTH set by DIM holds on both sides
Dim t$ Length 3 = "abc"
On Error Skip
t$ = "abcd"
If MM.Errno = 0 Then r$ = r$ + "[length vm]"
On Error Skip
Execute "t$ = " + Chr$(34) + "wxyz" + Chr$(34)
If MM.Errno = 0 Then r$ = r$ + "[length bridged]"

' by reference: the parameter follows the global onto its variable
Sub Bump(v)
  Execute "v = v + 1"
  v = v + 1
End Sub
q = 1
Bump q
If q <> 3 Then r$ = r$ + "[byref " + Str$(q) + "]"
Bump w
If w <> 2 Then r$ = r$ + "[byref new " + Str$(w) + "]"

' a SUB using a global for the first time, after a bridged statement made it
Sub FirstUse
  Execute "late = 4"
  late = late + 1
End Sub
FirstUse
If late <> 5 Then r$ = r$ + "[late " + Str$(late) + "]"

' a constant: read by a bridged statement, not changed by one
Const k = 9
Execute "kk = k * 2"
If kk <> 18 Then r$ = r$ + "[const read " + Str$(kk) + "]"
On Error Skip
Execute "k = 1"
If MM.Errno = 0 Or k <> 9 Then r$ = r$ + "[const changed]"

' a FOR loop's variable changed by a bridged statement
For i = 1 To 10
  If i = 3 Then Execute "i = 8"
  c = c + 1
Next
If i <> 11 Or c <> 5 Then r$ = r$ + "[for " + Str$(i) + Str$(c) + "]"

' a string kept across many bridged statements
For j = 1 To 100
  Execute "s$ = s$ + " + Chr$(34) + "." + Chr$(34)
  s$ = s$ + "-"
Next
If Len(s$) <> 202 Then r$ = r$ + "[string " + Str$(Len(s$)) + "]"

' a STATIC, with its LENGTH, seen by a bridged statement in its SUB
Sub St
  Static u$ Length 4
  Static calls
  calls = calls + 1
  u$ = u$ + "a"
  Execute "u$ = u$ + " + Chr$(34) + "b" + Chr$(34)
End Sub
St : St
On Error Ignore
St
If MM.Errno = 0 Then r$ = r$ + "[static length]"
On Error Abort

List Variables
If r$ <> "" Then Error r$
Print "ok"

' CLEAR: every variable gone; each is made again at its next use
Execute "Clear"
Print x; "["; s$; "]"
x = x + 1
Execute "x = x + 1"
Print x
List Variables
