' GAP: C21 the VM lets one name hold variables of different types
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 6
' EXPECT_BOTH_ERROR: Different type already declared
' The interpreter keeps one variable per name: X and X% are the same name,
' so declaring X% after X is an error. The VM keys its slots by the name
' with its suffix and makes two variables.
x = 1.5
x% = 2
Print x; x%
