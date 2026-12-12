' EXPECT_COMPILE: VM
' EXPECT_OUTPUT: sum 55
' '!ASM labels in a program run under OPTION COMPILE ON. RUN compiles a
' listing of the tokenised program, where `.top:` has become `.top`: the
' label still defines.
Sub AddUp(total%, n%)
  Local i%
  '!ASM
  .const ONE, 1
      mov      i, 1
      mov      total, 0
  .top:
      jgt      i, n, .done
      addi     total, total, i
      addi     i, i, ONE
      jmp      .top
  .done:
      exit
  '!ENDASM
End Sub
Dim s%
AddUp s%, 10
Print "sum"; s%
