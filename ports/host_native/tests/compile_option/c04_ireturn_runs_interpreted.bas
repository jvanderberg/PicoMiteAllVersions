' EXPECT_COMPILE: TEXT: interrupt (IRETURN)
' IRETURN marks a label interrupt handler.
Print "ok"
End

Handler:
  IReturn
