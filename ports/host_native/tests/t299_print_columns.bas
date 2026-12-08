' RUN_ARGS: --interp
' PRINT's column: a comma moves it to the next 8-column tab stop, as a
' terminal shows the tab it writes. A file has a column of its own, so TAB()
' in a PRINT #n line counts from the file's column and the console's is
' left alone.
Print "ab",;
p = Pos
Print
If p <> 9 Then Error "POS after a comma:" + Str$(p)
Print "abcdefghi",;
p = Pos
Print
If p <> 17 Then Error "POS after a comma at 10:" + Str$(p)
Print 1, 2; Tab(30);
p = Pos
Print "e"
If p <> 30 Then Error "TAB(30) after a comma:" + Str$(p)

Print "con";
Open "t299.txt" For Output As #1
Print #1, "abc"; Tab(10); "d"
Print #1, "x",; Tab(12); "y"
Close #1
p = Pos
Print
If p <> 4 Then Error "console column after PRINT #1:" + Str$(p)
Open "t299.txt" For Input As #1
f$ = Input$(40, #1)
Close #1
Kill "t299.txt"
w$ = "abc      d" + Chr$(13) + Chr$(10) + "x" + Chr$(9) + "   y" + Chr$(13) + Chr$(10)
If f$ <> w$ Then Error "file [" + f$ + "]"
Print "ok"
