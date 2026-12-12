' GAP: erase_ref
' STATUS: fixed
' FIX: branch review regressions
Dim a%=2
foo a%
If b% <> 7 Then Error "alias changed replacement"
Print "ok"
Sub foo x%
  On Error Skip 1
  Erase a%
  blocked%=MM.Errno
  On Error Clear
  On Error Abort
  If blocked%=0 Then Error "released active reference"
  Dim b%=7
  x%=99
End Sub
