' GAP: array_stride
' STATUS: fixed
' FIX: branch review regressions
Dim a$(2) Length 4
a$(0)="ABCD"
a$(1)="one"
foo a$()
If a$(0)<>"ABCD" Or a$(1)<>"Zne" Then Error "wrong SUB element"
r%=bar%(a$())
If a$(0)<>"ABCD" Or a$(1)<>"ZYe" Then Error "wrong FUNCTION element"
Print "ok"
Sub foo x$()
  Mid$(x$(1),1,1)="Z"
End Sub
Function bar%(x$())
  Mid$(x$(1),2,1)="Y"
  bar%=1
End Function
