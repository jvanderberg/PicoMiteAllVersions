' EXPECT_COMPILE: TEXT: compile error at line 5:
' A statement the compiler rejects makes RUN interpret the whole program.
' Replace the statement when the compiler learns it.
x = 1
Print @(10) "ok"
