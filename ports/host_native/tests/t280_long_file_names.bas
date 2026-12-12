' RUN_ARGS: --interp --sd-root=/tmp/mmbasic-t280
' File names longer than the path buffers are refused before they are
' copied. Interpreter only: the VM's file commands resolve paths with their
' own code (fidelity C20).
On Error Skip
Open String$(255, "a") For Output As #1
Print MM.ErrMsg$
On Error Skip
Open "A:" + String$(253, "a") For Output As #1
Print MM.ErrMsg$
Open "short.txt" For Output As #1
Print #1, "ok"
Close #1
Open "short.txt" For Input As #1
Line Input #1, a$
Close #1
Print a$
Kill "short.txt"
