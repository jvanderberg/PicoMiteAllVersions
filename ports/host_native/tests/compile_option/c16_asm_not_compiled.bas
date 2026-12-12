' EXPECT_ERROR: '!ASM not compiled: Too many local variables (max 64)
' EXPECT_OUTPUT: [24] Local v60
' A program with an '!ASM block that the compiler refuses (here a SUB with
' more LOCALs than it holds) stops with the compiler's reason: interpreted,
' the assembly lines would fail as BASIC.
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
Sub Many
  Local v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15, v16, v17, v18, v19
  Local v20, v21, v22, v23, v24, v25, v26, v27, v28, v29, v30, v31, v32, v33, v34, v35, v36, v37, v38, v39
  Local v40, v41, v42, v43, v44, v45, v46, v47, v48, v49, v50, v51, v52, v53, v54, v55, v56, v57, v58, v59
  Local v60, v61, v62, v63, v64, v65, v66, v67, v68, v69, v70, v71, v72, v73, v74, v75, v76, v77, v78, v79
  v79 = 1
End Sub
Dim s%
AddUp s%, 10
Print "sum"; s%
