' GAP: C6 an error in a bridged function under ON ERROR corrupts the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' FORMAT$ is bridged. Also covers V2.
s$ = "unchanged"
On Error Ignore
s$ = Format$(1.5, String$(250, "a") + "%20.3f")
On Error Clear
On Error Abort
If s$ <> "unchanged" Then Error "failed FORMAT$ still assigned s$, length" + Str$(Len(s$))
Print "ok"
