' Array initialisers in DIM, LOCAL and STATIC fill the elements in storage
' order, as the interpreter does: any number of dimensions, OPTION BASE 1,
' a single value for the first element, and exactly one value per element.
Option Base 1
Dim a%(3) = (10, 20, 30)
Print a%(1); a%(2); a%(3)
Dim m(2, 2) = (1, 2, 3, 4)
Print m(1, 1); m(2, 1); m(1, 2); m(2, 2)
Dim s$(2) Length 4 = ("ab", "cd")
Print s$(1); s$(2)
Dim one%(3) = 7
Print one%(1); one%(2); one%(3)
Dim f!(2) = (1, 2.5)
Print f!(1); f!(2)
On Error Skip : Dim few%(3) = (1, 2) : Print "few: "; MM.ErrMsg$
On Error Skip : Dim many%(2) = (1, 2, 3) : Print "many: "; MM.ErrMsg$
On Error Skip : Dim base%(1) : Print "base: "; MM.ErrMsg$
L : L
Print "done"

Sub L
  Local q%(2, 2) = (1, 2, 3, 4), w$(2) = ("x", "y"), z(2) = 3.5
  Static t%(2) = (5, 6)
  t%(1) = t%(1) + 1
  Print q%(1, 1); q%(2, 1); q%(1, 2); q%(2, 2); " "; w$(1); w$(2); z(1); z(2); t%(1); t%(2)
End Sub
