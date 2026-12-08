' RUN_ARGS: --interp
' MM.INFO is the device's fun_info on every port: keys the host used to
' answer with integer 0 now give the device's answer and type.
If MM.Info(VERSION) <> MM.Ver Then Error "VERSION"
If MM.Info$(OPTION DEFAULT) <> "Float" Then Error "OPTION DEFAULT " + MM.Info$(OPTION DEFAULT)
If MM.Info(OPTION BASE) <> 0 Then Error "OPTION BASE"
If MM.Info$(OPTION ANGLE) <> "RADIANS" Then Error "OPTION ANGLE"
Option Angle Degrees
If MM.Info$(OPTION ANGLE) <> "DEGREES" Then Error "OPTION ANGLE degrees"
Option Angle Radians
If MM.Info$(OPTION EXPLICIT) <> "Off" Then Error "OPTION EXPLICIT"
If MM.Info$(DEVICE) = "" Then Error "DEVICE empty"
If MM.Info$(DEVICE) <> MM.Device$ Then Error "DEVICE <> MM.DEVICE$"
If MM.Info(EXISTS DIR "/") <> 1 Then Error "EXISTS DIR /"
If MM.Info(EXISTS FILE "no_such_file.bas") <> 0 Then Error "EXISTS FILE missing"
Open "t298.txt" For Output As #1
Print #1, "hello"
Close #1
If MM.Info(EXISTS FILE "t298.txt") <> 1 Then Error "EXISTS FILE"
If MM.Info(FILESIZE "t298.txt") <> 7 Then Error "FILESIZE" + Str$(MM.Info(FILESIZE "t298.txt"))
If MM.Info(FILESIZE "no_such_file.bas") <> 0 Then Error "FILESIZE missing"
Kill "t298.txt"
If MM.Info(HRES) <> MM.HRes Then Error "HRES"
If MM.Info(VRES) <> MM.VRes Then Error "VRES"
If MM.Info$(PIN 1) = "" Then Error "PIN 1 empty"
If MM.Info(STACK) = 0 Then Error "STACK"
If MM.Info$(LINE) <> "27" Then Error "LINE " + MM.Info$(LINE)
On Error Skip
n = MM.Info(NO SUCH KEY)
If MM.ErrMsg$ <> "Syntax" Then Error "unknown key: " + MM.ErrMsg$
Print "ok"
