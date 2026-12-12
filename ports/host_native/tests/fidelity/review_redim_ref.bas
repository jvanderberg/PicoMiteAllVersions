' GAP: REDIM cannot replace an array while a BYREF element is live
' STATUS: fixed
' FIX: branch review regressions
Dim a%(4)
foo a%(2)
If a%(2)<>42 Then Error "lost reference"
Redim a%(8)
Print "ok"
Sub foo x%
  On Error Skip
  Redim Preserve a%(7)
  blocked%=MM.Errno
  On Error Clear
  On Error Abort
  If blocked%=0 Then Error "resized referenced array"
  x%=42
End Sub
