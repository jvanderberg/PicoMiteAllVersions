' MODE: --interp
' OPTION COMPILE ON / OFF / SHADOW set the option; other words are errors.
If MM.Info(Compile) <> "OFF" Then Error "default " + MM.Info(Compile)
Option Compile On
If MM.Info(Compile) <> "ON" Then Error "after ON: " + MM.Info(Compile)
Option Compile Off
If MM.Info(Compile) <> "OFF" Then Error "after OFF: " + MM.Info(Compile)
Option Compile Shadow
If MM.Info(Compile) <> "SHADOW" Then Error "after SHADOW: " + MM.Info(Compile)
Option Compile Off
On Error Skip 1
Option Compile Maybe
If MM.Errno = 0 Then Error "OPTION COMPILE MAYBE accepted"
On Error Clear
Print "ok"
