' EXPECT_ERROR: Error : '!ASM needs OPTION COMPILE ON or FRUN
' RUN under OPTION COMPILE OFF of a program with an '!ASM block stops
' before it starts, rather than at the first assembly line. The RUN that
' starts it is bridged from the VM, and the error is the new run's: it is
' not tagged with the VM line the RUN came from.
If MM.Info(Compile) <> "OFF" Then Option Compile Off : Run
Print "started"
Sub AddUp(total%, n%)
  Local i%
  '!ASM
      mov      i, 1
      mov      total, 0
  .top:
      jgt      i, n, .done
      addi     total, total, i
      addi     i, i, 1
      jmp      .top
  .done:
      exit
  '!ENDASM
End Sub
Dim s%
AddUp s%, 10
Print "sum"; s%
