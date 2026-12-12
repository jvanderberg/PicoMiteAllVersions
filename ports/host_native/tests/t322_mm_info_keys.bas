' Every MM.INFO key reaches the interpreter's answer, with its type, and
' MM.INFO(LINE) is the line it is on. Compare mode checks the engines agree.
Sub Where
  Print "sub line "; MM.Info(LINE)
End Sub
Print MM.Info(FCOLOUR), MM.Info(BCOLOUR)
Print "device " + MM.Info(DEVICE)
v = MM.Info(VERSION) : Print v = MM.Ver
Print MM.Info(OPTION BASE), MM.Info(OPTION ANGLE), MM.Info(OPTION EXPLICIT)
Print MM.Info(ERRNO), "["; MM.Info(ERRMSG); "]"
Print MM.Info(EXISTS FILE "nonexist.txt"), MM.Info(EXISTS DIR "/")
f$ = "nonexist.txt" : Print MM.Info(EXISTS FILE f$) + 1
Print Len(MM.Info(PATH)) > 0
Print MM.Info(UPTIME) >= 0
Print MM.Info(HPOS); MM.Info(VPOS)
Print "line " + MM.Info(LINE)
Where
Print "ok"
