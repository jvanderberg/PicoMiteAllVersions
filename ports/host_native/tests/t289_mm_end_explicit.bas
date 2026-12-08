' END runs SUB MM.END once; an END inside MM.END just ends
g% = 3
Print "body"
End
Print "not reached"
Sub MM.END
  Print "mmend ran"; g%
  End
  Print "not reached either"
End Sub
