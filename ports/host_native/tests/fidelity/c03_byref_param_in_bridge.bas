' GAP: C3 a bridged statement reads the wrong cell for a by-ref parameter
' STATUS: fixed
' FIX: compiler-update-plan.md Phase 5
' SORT is bridged; its fifth argument is the number of elements to sort.
Dim g%(4) = (5, 4, 3, 2, 1)
cnt% = 3
S cnt%
If g%(0) <> 3 Or g%(1) <> 4 Or g%(2) <> 5 Or g%(3) <> 2 Then Error "SORT used the wrong count"
Print "ok"
End

Sub S(n%)
  Sort g%(), , , , n%
End Sub
