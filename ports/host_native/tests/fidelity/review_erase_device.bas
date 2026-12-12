' GAP: Retained arrays must survive while a PID channel owns them
' STATUS: fixed
' FIX: branch review regressions
Dim p!(13)
p!(8)=0.1
Math PID Init 1,p!(),cb
On Error Skip
Erase p!
blocked%=MM.Errno
On Error Clear
On Error Abort
If blocked%=0 Then Error "erased active PID storage"
Math PID Stop 1
Erase p!
Print "ok"
End
Sub cb
End Sub
