' MODE: --interp
' EXPECT_OUTPUT: frun sum 55
' '!ASM labels under FRUN with no file name, which compiles a listing of the
' tokenised program, where `.top:` has become `.top`.
If Left$(MM.Info(Compile), 2) <> "VM" Then FRun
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
Print "frun sum"; s%
