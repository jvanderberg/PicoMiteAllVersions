' FOR ... STEP 0 counts as an upward loop, as in the interpreter: it runs
' while the variable is not above the limit, and not at all when it starts
' above it.
k = 0
For i = 1 To 3 Step 0
  k = k + 1
  If k > 4 Then Exit For
Next
If k <> 5 Or i <> 1 Then Error "STEP 0 loop: k =" + Str$(k) + " i =" + Str$(i)
n = 0
For f! = 5 To 3 Step 0
  n = n + 1
Next
If n <> 0 Then Error "STEP 0 loop from above the limit ran" + Str$(n) + " times"
Print "ok"
