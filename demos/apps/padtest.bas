' USB gamepad tester. Use OPTION USB KEYBOARD before connecting a pad.
Option Base 0
Dim integer ch, rowY, mask, i, slot, active(4)
Dim integer kind, jx, jy, jz, jw, lt, rt
Dim string labels(15), held$, k$
Data "R1","Start","Home","Select","L1","Down","Right","Up"
Data "Left","R2","Top","East","West","Bottom","L2","Extra"
For i = 0 To 15
  Read labels(i)
Next i
Cls
Print "USB GAMEPAD TEST    Move a stick or press a button.    Q to quit"
Print "Stick range 0-255, centre about 128. Face names follow position."
Do
  For slot = 0 To 3
    ch = (slot + 2) Mod 4 + 1
    rowY = 52 + 96 * slot
    kind = Device(Gamepad ch,T)
    If kind >= 128 And kind <= 131 Then
      active(ch) = 1
      mask = Device(Gamepad ch,B)
      jx = Device(Gamepad ch,LX)
      jy = Device(Gamepad ch,LY)
      jz = Device(Gamepad ch,RX)
      jw = Device(Gamepad ch,RY)
      lt = Device(Gamepad ch,L)
      rt = Device(Gamepad ch,R)
      held$ = ""
      For i = 0 To 15
        If mask And (1 << i) Then held$ = held$ + labels(i) + " "
      Next i
      Print @(0,rowY);"Channel";ch;"   Buttons &H";Hex$(mask,4);Space$(12);
      Print @(0,rowY+20);"Left";jx;",";jy;
      Print "   Right";jz;",";jw;
      Print "   L";lt;" R";rt;Space$(14);
      Print @(0,rowY+40);Left$(held$ + Space$(76),76);
    ElseIf active(ch) <> -1 Then
      active(ch) = -1
      Print @(0,rowY);"Channel";ch;"   Waiting for input...     ";
      Print @(0,rowY+20);Space$(76);
      Print @(0,rowY+40);Space$(76);
    EndIf
  Next slot
  Pause 50
  k$ = Inkey$
Loop Until Ucase$(k$) = "Q" Or k$ = Chr$(27)
Cls
