' GAP: C21 the VM lets a variable take the name of a SUB or FUNCTION
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 6
' EXPECT_BOTH_ERROR: A sub/fun has the same name
' A SUB, a FUNCTION and a variable share one set of names, without their
' suffixes: making s$ when there is a SUB S is an error in the interpreter.
' The VM keeps its variables apart from the SUBs and makes it.
s$ = "keep"
Print s$
Sub S
End Sub
