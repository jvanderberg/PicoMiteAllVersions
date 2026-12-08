' GOTO, GOSUB and ON to a line given by an expression, and RESTORE to a line
' (a number, an expression or a numeric variable) or to a label named by a
' string, are looked up when the statement runs. Of two lines with one
' number the first is the target. A missing target is only an error when the
' statement runs, and ON ERROR SKIP skips it.
Dim n%, r%, s$, k%
n% = 1000
GoSub (n% + 10)
On 2 GoSub 1000, (n% + 20), 1000
Restore 2010
Read s$ : Print s$
r% = 2000
Restore r%
Read s$ : Print s$
Restore "Data.Two"
Read s$ : Print s$
s$ = "data.one"
Restore s$
Read s$ : Print s$
Restore 2000 + 10
Read s$ : Print s$
If n% > 0 Then GoSub 1000 Else GoSub 1010
If n% < 0 Then GoTo 9999
If n% < 0 Then GoTo No.Such.Label
On Error Skip
GoTo (9999)
Print "skipped a missing line"
Twice
k% = 0
GoTo 3000
1000 Print "one thousand" : Return
1010 Print "ten ten" : Return
1020 Print "ten twenty" : Return
Data.One:
2000 Data "a"
2010 Data "b"
Data.Two: Data "c"
3000 Print "at 3000"; k%
3000 Print "the second 3000"
Inc k%
If k% < 3 Then GoTo (3000)
End
Sub Twice
  GoSub (1000)
  Print "back in the SUB"
End Sub
