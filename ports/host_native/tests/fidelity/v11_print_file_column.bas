' GAP: V11 the VM's PRINT #n counts TAB() and POS from the console's column
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' The interpreter gives each file its own column (PRINT #n sets POS to the
' file's column while its items are evaluated); the VM evaluates TAB() with
' the console's column, so a file line after console output is misaligned.
Print "console";
Open "v11.txt" For Output As #1
Print #1, "abc"; Tab(10); "d"
Close #1
Print
Open "v11.txt" For Input As #1
Line Input #1, f$
Close #1
Kill "v11.txt"
If f$ <> "abc      d" Then Error "file [" + f$ + "]"
Print "ok"
