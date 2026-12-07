' RUN_ARGS: --interp
' LIST SYSTEM I2C and LIST PINS are C, not stored BASIC programs: they
' report their errors directly and leave no variables behind.
On Error Skip
List System I2C
Print MM.ErrMsg$
On Error Skip
List Pins
Print MM.ErrMsg$
On Error Skip
List System I2C extra
Print MM.ErrMsg$
Dim _ad = 5
Print _ad
