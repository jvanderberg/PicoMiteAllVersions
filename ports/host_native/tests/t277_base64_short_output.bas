' EXPECT_BOTH_ERROR: Too many elements for string output
' BASE64 output into a LENGTH string respects that length.
Dim s$ Length 4
i$ = "hello world"
n = Math(BASE64 ENCODE i$, s$)
Print s$
