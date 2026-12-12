' t260 — STR$ and HEX$ / OCT$ / BIN$ with their optional arguments, which
' the VM's own one-argument versions leave to the interpreter's.
PRINT STR$(3.14159, 4, 2)
PRINT STR$(42, 6)
PRINT STR$(-7, 5, 3, "0")
PRINT STR$(2.5)
PRINT HEX$(255, 4); " "; OCT$(8, 3); " "; BIN$(5, 8)
PRINT HEX$(255)
x = 12.345
PRINT STR$(x * 2, 3, 1)
