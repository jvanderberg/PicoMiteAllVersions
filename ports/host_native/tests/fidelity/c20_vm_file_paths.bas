' GAP: C20 VM file commands resolve paths with their own code: a long name is cut short
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' EXPECT_BOTH_ERROR: Error : Filename > 254 characters
Open String$(255, "a") For Output As #1
Close #1
