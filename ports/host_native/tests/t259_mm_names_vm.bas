' t259 — MM. names in the VM: MM.ERRNO, MM.ERRMSG$, MM.VER, MM.DEVICE$,
' MM.FONTWIDTH and the rest are the interpreter's ~(letter) functions,
' not variables that read 0 or "".
ON ERROR SKIP
ERROR "boom"
PRINT "errno "; MM.ERRNO
PRINT "errmsg "; MM.ERRMSG$
ON ERROR CLEAR
IF MM.VER > 0 THEN PRINT "ver ok"
IF LEN(MM.DEVICE$) > 0 THEN PRINT "device ok"
PRINT "font "; MM.FONTWIDTH; MM.FONTHEIGHT
e$ = MM.ERRMSG$
PRINT "cleared ["; e$; "]"
