' Shapes wholly or partly off the screen leave the screen's edges alone: a
' BOX, TRIANGLE, CIRCLE or LINE off one edge draws nothing, and one partly off
' draws only its part on the screen
Option Explicit
Option Default Integer
Dim W, H, bg, fg, n, bad, y, x
W = MM.HRes : H = MM.VRes
CLS RGB(BLACK)
bg = Pixel(W \ 2, H \ 2)
Pixel W \ 2, H \ 2, RGB(WHITE) : fg = Pixel(W \ 2, H \ 2) : Pixel W \ 2, H \ 2, RGB(BLACK)
Box -40, 20, 30, 30, 1, RGB(WHITE), RGB(WHITE)
For y = 20 To 49 : want 0, y, bg, "BOX off the left" : Next
Box W + 5, 20, 30, 30, 1, RGB(WHITE), RGB(WHITE)
For y = 20 To 49 : want W - 1, y, bg, "BOX off the right" : Next
Box 20, -40, 30, 30, 1, RGB(WHITE), RGB(WHITE)
For x = 20 To 49 : want x, 0, bg, "BOX off the top" : Next
Box 20, H + 5, 30, 30, 1, RGB(WHITE), RGB(WHITE)
For x = 20 To 49 : want x, H - 1, bg, "BOX off the bottom" : Next
Triangle -60, H \ 2, -10, H \ 2 - 20, -10, H \ 2 + 20, RGB(WHITE), RGB(WHITE)
For y = H \ 2 - 20 To H \ 2 + 20 : want 0, y, bg, "TRIANGLE off the left" : Next
Circle W + 30, H \ 2, 20, 1, 1, RGB(WHITE), RGB(WHITE)
For y = H \ 2 - 20 To H \ 2 + 20 : want W - 1, y, bg, "CIRCLE off the right" : Next
Line -50, 30, -10, 30, 1, RGB(WHITE)
want 0, 30, bg, "LINE off the left"
Box -5, 60, 20, 10, 0, RGB(WHITE), RGB(WHITE)
For x = 0 To 14 : want x, 60, fg, "BOX partly off: its part" : Next
want 15, 60, bg, "BOX partly off: beyond it"
want 0, 59, bg, "BOX partly off: above it"
want 0, 70, bg, "BOX partly off: below it"
Circle -5, H - 30, 12, 1, 1, RGB(WHITE), RGB(WHITE)
want 0, H - 30, fg, "CIRCLE partly off: its middle"
want 0, H - 30 - 14, bg, "CIRCLE partly off: above it"
want 0, H - 30 + 14, bg, "CIRCLE partly off: below it"
Triangle W - 10, 100, W + 40, 80, W + 40, 120, RGB(WHITE), RGB(WHITE)
want W - 1, 100, fg, "TRIANGLE partly off: its tip row"
want W - 1, 84, bg, "TRIANGLE partly off: a row wholly off"
want W - 1, 116, bg, "TRIANGLE partly off: another"
If bad Then Error Str$(bad) + " of" + Str$(n) + " checks wrong"
Print "ok"

Sub want px, py, v, what$
  n = n + 1
  If Pixel(px, py) <> v Then
    bad = bad + 1
    If bad <= 5 Then Print "  "; what$; " at"; px; ","; py; ": got &H"; Hex$(Pixel(px, py))
  EndIf
End Sub
