' GAP: V6 a long line of MIN( calls (M2 in the interpreter)
' STATUS: fixed
' FIX: upstream-trueup-plan.md T1 (M2); compiler-update-plan.md Phase 3 (V6)
' EXPECT_BOTH_ERROR: Line is too long
' A program line over 255 characters is refused by every loader, as on the
' device. The interpreter used to cut it short and then overrun a buffer
' listing the cut line; the VM failed it with an unrelated syntax error.
x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2):x = Min(1,2)
If x <> 1 Then Error "x =" + Str$(x)
Print "ok"
