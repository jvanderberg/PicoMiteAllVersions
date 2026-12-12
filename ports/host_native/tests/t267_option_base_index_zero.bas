' EXPECT_BOTH_ERROR:
' Under OPTION BASE 1, index 0 is out of range in both engines.
Option Base 1
Dim a(3)
a(0) = 1
Print "not reached"
