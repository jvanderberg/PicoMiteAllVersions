' GAP: erase_loop
' STATUS: fixed
' FIX: branch review regressions
Dim k%=0
For i%=1 To 2
  On Error Skip 1
  Erase i%
  blocked%=MM.Errno
  On Error Clear
  On Error Abort
  If blocked%=0 Then Error "released active reference"
  k%=k%+1
  If k%=1 Then Dim b%=7
Next i%
If b% <> 7 Or k% <> 2 Then Error "reused loop variable"
Print "ok"
