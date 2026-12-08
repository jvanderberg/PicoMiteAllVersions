' GAP: C18 the VM skips the interpreter's argument range checks
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' EXPECT_BOTH_ERROR: 0 is invalid (valid is 1 to 255)
s$ = "abc"
n = 0
Print Mid$(s$, n)
