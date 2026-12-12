' GAP: C22 file functions the VM bridges cannot see files the VM opened
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' The VM keeps its own table of open files; INPUT$(n, #f) runs in the
' interpreter, which finds file #f closed.
Open "c22.txt" For Output As #1
Print #1, "hello"
Close #1
Open "c22.txt" For Input As #1
f$ = Input$(5, #1)
Close #1
Kill "c22.txt"
If f$ <> "hello" Then Error "INPUT$ [" + f$ + "]"
Print "ok"
