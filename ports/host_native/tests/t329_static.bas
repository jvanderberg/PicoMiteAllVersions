' STATIC arrays, STATIC ... LENGTH and initialisers, set up on the first call
' only, and STATIC variables seen by statements the VM hands to the
' interpreter (MID$, SORT, MM.ErrMsg$) and from outside as SUBNAME.VAR.
For i = 1 To 3 : Count : Next
Print "outside:"; Count.c%(1); " "; Count.s$
On Error Ignore : Grow : Grow : Grow : Print "length: "; MM.ErrMsg$ : On Error Abort
Sorted : Sorted
Print Twice(1); Twice(2); Twice(3)
Print "done"

Sub Count
  Static c%(2) = (5, 6, 7), s$ Length 3, f!(1, 1), t$(1) Length 2 = "?", n% = 100
  c%(1) = c%(1) + 1 : f!(1, 1) = f!(1, 1) + 0.5 : n% = n% + 1
  If Len(s$) < 3 Then s$ = s$ + "x"
  Mid$(s$, 1, 1) = Chr$(64 + i)
  Print c%(1); " "; s$; f!(1, 1); " "; t$(0); t$(1); n%; " "; MM.ErrMsg$
End Sub

Sub Grow
  Static g$ Length 2
  g$ = g$ + "z"
  Print "grow "; g$
End Sub

Sub Sorted
  Static w$(3) Length 5, k%
  k% = k% + 1
  w$(0) = "pear" : w$(1) = "fig" : w$(2) = "kiwi" : w$(3) = Str$(k%)
  Sort w$()
  Print w$(0); ","; w$(1); ","; w$(2); ","; w$(3); " "; Len(w$(1))
  On Error Skip : w$(2) = "banana" : Print MM.ErrMsg$; " "; w$(2)
End Sub

Function Twice(x)
  Static total
  total = total + x
  Twice = total * 2
End Function
