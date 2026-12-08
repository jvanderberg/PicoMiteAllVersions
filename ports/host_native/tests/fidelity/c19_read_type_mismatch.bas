' GAP: C19 READ of a string into a number fails differently in the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' EXPECT_BOTH_ERROR: Error : Expected a number
' EXPECT_ERROR_LINE: 6
Data "x"
Read n
Print n
