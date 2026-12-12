' A SUB's or FUNCTION's parameter list is read on its first call and kept:
' every later call takes the same forms (BYVAL, BYREF, AS types, suffixes,
' empty arrays, a structure, missing arguments). Sixty SUBs with long
' parameter names fill more than one of the blocks the lists are kept in.
Type Pt
  x As Integer
  y As Integer
End Type
Dim p As Pt
Dim arr%(3), t%, k%, s$, f!
p.x = 3 : p.y = 4
For k% = 1 To 3
  t% = 5 : s$ = "s" : f! = 1.5
  Forms t%, s$, f!, 7
  Print t%; " "; s$; f!
  Print Typed%(k%, "ab", 2.5); Typed%(k%)
  arr%(1) = k%
  Print SumArr%(arr%()); PtSum%(p); Fact%(k% + 3)
Next
For k% = 1 To 2
  Long0 k%, 0
  Long1 k%, 1
  Long2 k%, 2
  Long3 k%, 3
  Long4 k%, 4
  Long5 k%, 5
  Long6 k%, 6
  Long7 k%, 7
  Long8 k%, 8
  Long9 k%, 9
  Long10 k%, 10
  Long11 k%, 11
  Long12 k%, 12
  Long13 k%, 13
  Long14 k%, 14
  Long15 k%, 15
  Long16 k%, 16
  Long17 k%, 17
  Long18 k%, 18
  Long19 k%, 19
  Long20 k%, 20
  Long21 k%, 21
  Long22 k%, 22
  Long23 k%, 23
  Long24 k%, 24
  Long25 k%, 25
  Long26 k%, 26
  Long27 k%, 27
  Long28 k%, 28
  Long29 k%, 29
  Long30 k%, 30
  Long31 k%, 31
  Long32 k%, 32
  Long33 k%, 33
  Long34 k%, 34
  Long35 k%, 35
  Long36 k%, 36
  Long37 k%, 37
  Long38 k%, 38
  Long39 k%, 39
  Long40 k%, 40
  Long41 k%, 41
  Long42 k%, 42
  Long43 k%, 43
  Long44 k%, 44
  Long45 k%, 45
  Long46 k%, 46
  Long47 k%, 47
  Long48 k%, 48
  Long49 k%, 49
  Long50 k%, 50
  Long51 k%, 51
  Long52 k%, 52
  Long53 k%, 53
  Long54 k%, 54
  Long55 k%, 55
  Long56 k%, 56
  Long57 k%, 57
  Long58 k%, 58
  Long59 k%, 59
Next
Print "long"; t%
Sub Forms ByRef a%, b$, ByVal c!, Optional_d
  a% = a% * 2 : b$ = b$ + "!" : c! = c! * 2
  Print "forms"; a%; " "; b$; c!; Optional_d
End Sub
Function Typed%(n As Integer, word As String, x As Float)
  Typed% = n * 100 + Len(word) * 10 + Int(x)
End Function
Function SumArr%(a%())
  Local i%
  For i% = 0 To 3 : SumArr% = SumArr% + a%(i%) : Next
End Function
Function PtSum%(q As Pt)
  PtSum% = q.x + q.y
End Function
Function Fact%(n%)
  If n% <= 1 Then Fact% = 1 Else Fact% = n% * Fact%(n% - 1)
End Function
Sub Long0 the_first_parameter_name_0%, the_second_parameter_0%
  t% = t% + the_first_parameter_name_0% + the_second_parameter_0%
End Sub
Sub Long1 the_first_parameter_name_1%, the_second_parameter_1%
  t% = t% + the_first_parameter_name_1% + the_second_parameter_1%
End Sub
Sub Long2 the_first_parameter_name_2%, the_second_parameter_2%
  t% = t% + the_first_parameter_name_2% + the_second_parameter_2%
End Sub
Sub Long3 the_first_parameter_name_3%, the_second_parameter_3%
  t% = t% + the_first_parameter_name_3% + the_second_parameter_3%
End Sub
Sub Long4 the_first_parameter_name_4%, the_second_parameter_4%
  t% = t% + the_first_parameter_name_4% + the_second_parameter_4%
End Sub
Sub Long5 the_first_parameter_name_5%, the_second_parameter_5%
  t% = t% + the_first_parameter_name_5% + the_second_parameter_5%
End Sub
Sub Long6 the_first_parameter_name_6%, the_second_parameter_6%
  t% = t% + the_first_parameter_name_6% + the_second_parameter_6%
End Sub
Sub Long7 the_first_parameter_name_7%, the_second_parameter_7%
  t% = t% + the_first_parameter_name_7% + the_second_parameter_7%
End Sub
Sub Long8 the_first_parameter_name_8%, the_second_parameter_8%
  t% = t% + the_first_parameter_name_8% + the_second_parameter_8%
End Sub
Sub Long9 the_first_parameter_name_9%, the_second_parameter_9%
  t% = t% + the_first_parameter_name_9% + the_second_parameter_9%
End Sub
Sub Long10 the_first_parameter_name_10%, the_second_parameter_10%
  t% = t% + the_first_parameter_name_10% + the_second_parameter_10%
End Sub
Sub Long11 the_first_parameter_name_11%, the_second_parameter_11%
  t% = t% + the_first_parameter_name_11% + the_second_parameter_11%
End Sub
Sub Long12 the_first_parameter_name_12%, the_second_parameter_12%
  t% = t% + the_first_parameter_name_12% + the_second_parameter_12%
End Sub
Sub Long13 the_first_parameter_name_13%, the_second_parameter_13%
  t% = t% + the_first_parameter_name_13% + the_second_parameter_13%
End Sub
Sub Long14 the_first_parameter_name_14%, the_second_parameter_14%
  t% = t% + the_first_parameter_name_14% + the_second_parameter_14%
End Sub
Sub Long15 the_first_parameter_name_15%, the_second_parameter_15%
  t% = t% + the_first_parameter_name_15% + the_second_parameter_15%
End Sub
Sub Long16 the_first_parameter_name_16%, the_second_parameter_16%
  t% = t% + the_first_parameter_name_16% + the_second_parameter_16%
End Sub
Sub Long17 the_first_parameter_name_17%, the_second_parameter_17%
  t% = t% + the_first_parameter_name_17% + the_second_parameter_17%
End Sub
Sub Long18 the_first_parameter_name_18%, the_second_parameter_18%
  t% = t% + the_first_parameter_name_18% + the_second_parameter_18%
End Sub
Sub Long19 the_first_parameter_name_19%, the_second_parameter_19%
  t% = t% + the_first_parameter_name_19% + the_second_parameter_19%
End Sub
Sub Long20 the_first_parameter_name_20%, the_second_parameter_20%
  t% = t% + the_first_parameter_name_20% + the_second_parameter_20%
End Sub
Sub Long21 the_first_parameter_name_21%, the_second_parameter_21%
  t% = t% + the_first_parameter_name_21% + the_second_parameter_21%
End Sub
Sub Long22 the_first_parameter_name_22%, the_second_parameter_22%
  t% = t% + the_first_parameter_name_22% + the_second_parameter_22%
End Sub
Sub Long23 the_first_parameter_name_23%, the_second_parameter_23%
  t% = t% + the_first_parameter_name_23% + the_second_parameter_23%
End Sub
Sub Long24 the_first_parameter_name_24%, the_second_parameter_24%
  t% = t% + the_first_parameter_name_24% + the_second_parameter_24%
End Sub
Sub Long25 the_first_parameter_name_25%, the_second_parameter_25%
  t% = t% + the_first_parameter_name_25% + the_second_parameter_25%
End Sub
Sub Long26 the_first_parameter_name_26%, the_second_parameter_26%
  t% = t% + the_first_parameter_name_26% + the_second_parameter_26%
End Sub
Sub Long27 the_first_parameter_name_27%, the_second_parameter_27%
  t% = t% + the_first_parameter_name_27% + the_second_parameter_27%
End Sub
Sub Long28 the_first_parameter_name_28%, the_second_parameter_28%
  t% = t% + the_first_parameter_name_28% + the_second_parameter_28%
End Sub
Sub Long29 the_first_parameter_name_29%, the_second_parameter_29%
  t% = t% + the_first_parameter_name_29% + the_second_parameter_29%
End Sub
Sub Long30 the_first_parameter_name_30%, the_second_parameter_30%
  t% = t% + the_first_parameter_name_30% + the_second_parameter_30%
End Sub
Sub Long31 the_first_parameter_name_31%, the_second_parameter_31%
  t% = t% + the_first_parameter_name_31% + the_second_parameter_31%
End Sub
Sub Long32 the_first_parameter_name_32%, the_second_parameter_32%
  t% = t% + the_first_parameter_name_32% + the_second_parameter_32%
End Sub
Sub Long33 the_first_parameter_name_33%, the_second_parameter_33%
  t% = t% + the_first_parameter_name_33% + the_second_parameter_33%
End Sub
Sub Long34 the_first_parameter_name_34%, the_second_parameter_34%
  t% = t% + the_first_parameter_name_34% + the_second_parameter_34%
End Sub
Sub Long35 the_first_parameter_name_35%, the_second_parameter_35%
  t% = t% + the_first_parameter_name_35% + the_second_parameter_35%
End Sub
Sub Long36 the_first_parameter_name_36%, the_second_parameter_36%
  t% = t% + the_first_parameter_name_36% + the_second_parameter_36%
End Sub
Sub Long37 the_first_parameter_name_37%, the_second_parameter_37%
  t% = t% + the_first_parameter_name_37% + the_second_parameter_37%
End Sub
Sub Long38 the_first_parameter_name_38%, the_second_parameter_38%
  t% = t% + the_first_parameter_name_38% + the_second_parameter_38%
End Sub
Sub Long39 the_first_parameter_name_39%, the_second_parameter_39%
  t% = t% + the_first_parameter_name_39% + the_second_parameter_39%
End Sub
Sub Long40 the_first_parameter_name_40%, the_second_parameter_40%
  t% = t% + the_first_parameter_name_40% + the_second_parameter_40%
End Sub
Sub Long41 the_first_parameter_name_41%, the_second_parameter_41%
  t% = t% + the_first_parameter_name_41% + the_second_parameter_41%
End Sub
Sub Long42 the_first_parameter_name_42%, the_second_parameter_42%
  t% = t% + the_first_parameter_name_42% + the_second_parameter_42%
End Sub
Sub Long43 the_first_parameter_name_43%, the_second_parameter_43%
  t% = t% + the_first_parameter_name_43% + the_second_parameter_43%
End Sub
Sub Long44 the_first_parameter_name_44%, the_second_parameter_44%
  t% = t% + the_first_parameter_name_44% + the_second_parameter_44%
End Sub
Sub Long45 the_first_parameter_name_45%, the_second_parameter_45%
  t% = t% + the_first_parameter_name_45% + the_second_parameter_45%
End Sub
Sub Long46 the_first_parameter_name_46%, the_second_parameter_46%
  t% = t% + the_first_parameter_name_46% + the_second_parameter_46%
End Sub
Sub Long47 the_first_parameter_name_47%, the_second_parameter_47%
  t% = t% + the_first_parameter_name_47% + the_second_parameter_47%
End Sub
Sub Long48 the_first_parameter_name_48%, the_second_parameter_48%
  t% = t% + the_first_parameter_name_48% + the_second_parameter_48%
End Sub
Sub Long49 the_first_parameter_name_49%, the_second_parameter_49%
  t% = t% + the_first_parameter_name_49% + the_second_parameter_49%
End Sub
Sub Long50 the_first_parameter_name_50%, the_second_parameter_50%
  t% = t% + the_first_parameter_name_50% + the_second_parameter_50%
End Sub
Sub Long51 the_first_parameter_name_51%, the_second_parameter_51%
  t% = t% + the_first_parameter_name_51% + the_second_parameter_51%
End Sub
Sub Long52 the_first_parameter_name_52%, the_second_parameter_52%
  t% = t% + the_first_parameter_name_52% + the_second_parameter_52%
End Sub
Sub Long53 the_first_parameter_name_53%, the_second_parameter_53%
  t% = t% + the_first_parameter_name_53% + the_second_parameter_53%
End Sub
Sub Long54 the_first_parameter_name_54%, the_second_parameter_54%
  t% = t% + the_first_parameter_name_54% + the_second_parameter_54%
End Sub
Sub Long55 the_first_parameter_name_55%, the_second_parameter_55%
  t% = t% + the_first_parameter_name_55% + the_second_parameter_55%
End Sub
Sub Long56 the_first_parameter_name_56%, the_second_parameter_56%
  t% = t% + the_first_parameter_name_56% + the_second_parameter_56%
End Sub
Sub Long57 the_first_parameter_name_57%, the_second_parameter_57%
  t% = t% + the_first_parameter_name_57% + the_second_parameter_57%
End Sub
Sub Long58 the_first_parameter_name_58%, the_second_parameter_58%
  t% = t% + the_first_parameter_name_58% + the_second_parameter_58%
End Sub
Sub Long59 the_first_parameter_name_59%, the_second_parameter_59%
  t% = t% + the_first_parameter_name_59% + the_second_parameter_59%
End Sub
