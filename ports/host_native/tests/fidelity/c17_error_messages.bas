' GAP: C17 VM runtime errors are worded differently from the interpreter's
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' EXPECT_BOTH_ERROR: Error : Divide by zero
x = 1
y = 0
Print x / y
