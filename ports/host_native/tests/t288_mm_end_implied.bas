' SUB MM.END runs when the program runs off its last line (an implied END),
' and sees the program's variables
g% = 7
Print "body"
Sub MM.END
  Print "mmend ran"; g%
End Sub
