' GAP: C9 TRACE prints no line numbers under the VM
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 3
' Compare mode checks that both engines print the same trace.
Trace On
a = 1
b = 2
Trace Off
Print "ok"
