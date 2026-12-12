' A float result of +infinity is "Overflow" for +, *, / and ^, as in the
' interpreter; a subtraction reaching -infinity is not an error.
' Compare mode checks the engines agree.
x! = 1e308 : n% = 2
On Error Skip
y! = x! * 10 : Print MM.ErrMsg$
On Error Skip
y! = x! + x! : Print MM.ErrMsg$
On Error Skip
y! = x! / 0.1 : Print MM.ErrMsg$
On Error Skip
y! = x! ^ n% : Print MM.ErrMsg$
On Error Skip
y! = 10 ^ (x! / 1e305) : Print MM.ErrMsg$
y! = -x! - x! : Print y!
y! = -x! * 10 : Print y!
Print x! * 1.5 / 2
