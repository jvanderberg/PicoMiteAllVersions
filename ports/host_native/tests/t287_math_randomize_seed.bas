' MATH RANDOMIZE: 0 seeds like the default, a seed up to 4294967295 is taken,
' MATH(RAND) stays in 0 <= n < 1 and a seed repeats its sequence.
Math Randomize 0
z% = 0
For i% = 1 To 20
  If Math(Rand) <> 0 Then z% = z% + 1
Next
Print "nonzero"; z%
Math Randomize 2^31
a = Math(Rand)
Math Randomize 4294967295
b = Math(Rand)
Math Randomize 2^31
Print "repeat"; a = Math(Rand); " "; a <> b
ok% = 1
Math Randomize 12345
For i% = 1 To 1000
  r = Math(Rand)
  If r < 0 Or r >= 1 Then ok% = 0
Next
Print "range"; ok%
If z% < 19 Or ok% <> 1 Then Error "MATH RAND"
