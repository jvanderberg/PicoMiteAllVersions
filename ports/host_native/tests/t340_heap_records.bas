' Variable records live in heap chunks. More globals than one chunk holds,
' ERASE and making them again, CLEAR, short strings kept in their records
' (CONST, STATIC, SUB arguments, FUNCTION results, ERASE), and the local
' stack past one chunk.
Dim g1%, g2%, g3%, g4%, g5%, g6%, g7%, g8%, g9%, g10%
Dim g11%, g12%, g13%, g14%, g15%, g16%, g17%, g18%, g19%, g20%
Dim g21%, g22%, g23%, g24%, g25%, g26%, g27%, g28%, g29%, g30%
Dim g31%, g32%, g33%, g34%, g35%, g36%, g37%, g38%, g39%, g40%
Dim g41%, g42%, g43%, g44%, g45%, g46%, g47%, g48%, g49%, g50%
Dim g51%, g52%, g53%, g54%, g55%, g56%, g57%, g58%, g59%, g60%
Dim g61%, g62%, g63%, g64%, g65%, g66%, g67%, g68%, g69%, g70%
Dim g71%, g72%, g73%, g74%, g75%, g76%, g77%, g78%, g79%, g80%
g1% = 1
g2% = 2
g3% = 3
g4% = 4
g5% = 5
g6% = 6
g7% = 7
g8% = 8
g9% = 9
g10% = 10
g11% = 11
g12% = 12
g13% = 13
g14% = 14
g15% = 15
g16% = 16
g17% = 17
g18% = 18
g19% = 19
g20% = 20
g21% = 21
g22% = 22
g23% = 23
g24% = 24
g25% = 25
g26% = 26
g27% = 27
g28% = 28
g29% = 29
g30% = 30
g31% = 31
g32% = 32
g33% = 33
g34% = 34
g35% = 35
g36% = 36
g37% = 37
g38% = 38
g39% = 39
g40% = 40
g41% = 41
g42% = 42
g43% = 43
g44% = 44
g45% = 45
g46% = 46
g47% = 47
g48% = 48
g49% = 49
g50% = 50
g51% = 51
g52% = 52
g53% = 53
g54% = 54
g55% = 55
g56% = 56
g57% = 57
g58% = 58
g59% = 59
g60% = 60
g61% = 61
g62% = 62
g63% = 63
g64% = 64
g65% = 65
g66% = 66
g67% = 67
g68% = 68
g69% = 69
g70% = 70
g71% = 71
g72% = 72
g73% = 73
g74% = 74
g75% = 75
g76% = 76
g77% = 77
g78% = 78
g79% = 79
g80% = 80
Dim s1$ = "ab", s2$ = "cd", long$ = String$(100, "x")
Const C$ = "hi"
Dim t%, k%, r$
t% = 0
t% = 0
t% = t% + g1% + g2% + g3% + g4% + g5% + g6% + g7% + g8% + g9% + g10%
t% = t% + g11% + g12% + g13% + g14% + g15% + g16% + g17% + g18% + g19% + g20%
t% = t% + g21% + g22% + g23% + g24% + g25% + g26% + g27% + g28% + g29% + g30%
t% = t% + g31% + g32% + g33% + g34% + g35% + g36% + g37% + g38% + g39% + g40%
t% = t% + g41% + g42% + g43% + g44% + g45% + g46% + g47% + g48% + g49% + g50%
t% = t% + g51% + g52% + g53% + g54% + g55% + g56% + g57% + g58% + g59% + g60%
t% = t% + g61% + g62% + g63% + g64% + g65% + g66% + g67% + g68% + g69% + g70%
t% = t% + g71% + g72% + g73% + g74% + g75% + g76% + g77% + g78% + g79% + g80%
Print "sum"; t%
Erase g5%, g40%, s1$
Dim g5% = 500, s1$ = "zz", g81% = 81
Print g4%; g5%; g6%; g39%; g41%; g81%; " "; s1$; s2$; Len(long$); C$
For k% = 1 To 300
  r$ = Twice$("q")
  Keep
  ByRef s2$
Next
Print r$; " "; s2$; Kept$()
Print "deep"; Deep%(25)
Clear
Dim a%, b$
a% = 7 : b$ = "ok"
Print a%; b$
Function Twice$(x$)
  Twice$ = x$ + x$
End Function
Sub Keep
  Static n%, w$ = "s"
  n% = n% + 1
  If n% = 300 Then w$ = w$ + Str$(n%)
End Sub
Function Kept$()
  Static w$ = "s"
  Kept$ = w$
End Function
Sub ByRef v$
  v$ = "cd"
End Sub
Function Deep%(n%)
  Local a%, b%, c$ = "x"
  a% = n% : b% = 1
  If n% > 0 Then Deep% = Deep%(n% - 1) + b% Else Deep% = Len(c$)
End Function
