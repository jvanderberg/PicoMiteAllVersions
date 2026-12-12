' DIM s$(n) LENGTH m packs elements at m+1 bytes. The VM must index and
' store with that stride, not the default 256 bytes per element.
Dim s$(4) Length 5
For i = 0 To 4
  s$(i) = String$(i + 1, Chr$(65 + i))
Next
For i = 0 To 4
  If s$(i) <> String$(i + 1, Chr$(65 + i)) Then Error "s$(" + Str$(i) + ") = " + s$(i)
Next
s$(2) = ""
If s$(2) <> "" Or s$(3) <> "DDDD" Then Error "clearing one element touched another"

Dim g$(2, 3) Length 3
For i = 0 To 2
  For j = 0 To 3
    g$(i, j) = Str$(i * 10 + j)
  Next
Next
If g$(2, 3) <> "23" Or g$(1, 0) <> "10" Then Error "2-D LENGTH array"

Dim t$(1) Length 12, u$(1) Length 2
t$(1) = "twelve chars"
u$(0) = "ab" : u$(1) = "cd"
If t$(1) <> "twelve chars" Or u$(0) + u$(1) <> "abcd" Then Error "mixed LENGTH arrays"
Print s$(0); s$(4); g$(0, 1); t$(1); u$(1)
