' PEEK and POKE reach program memory on every port: VARADDR, the sized
' forms, VAR offsets, MEMORY COPY from a PEEKed address, and BLIT MEMORY from
' an image built with POKE
Dim integer a(3), b(3), img(3), ad
ad = Peek(VarAddr a())
Poke Integer ad, 1234567
If a(0) <> 1234567 Then Error "POKE INTEGER: " + Str$(a(0))
Poke Byte ad + 8, 255
If a(1) <> 255 Then Error "POKE BYTE: " + Str$(a(1))
Poke Short ad + 16, 513
If a(2) <> 513 Then Error "POKE SHORT: " + Str$(a(2))
Poke Float ad + 24, 1.5
If Peek(Float ad + 24) <> 1.5 Then Error "PEEK FLOAT"
If Peek(Integer ad) <> 1234567 Then Error "PEEK INTEGER"
If Peek(Int8 ad + 8) <> 255 Then Error "PEEK INT8"
If Peek(Short ad + 16) <> 513 Then Error "PEEK SHORT"
If Peek(Word ad) <> 1234567 Then Error "PEEK WORD"
Poke Var b(), 16, 7
If b(2) <> 7 Then Error "POKE VAR: " + Str$(b(2))
If Peek(Var b(), 16) <> 7 Then Error "PEEK VAR"
Memory Copy ad, Peek(VarAddr b()), 8
If b(0) <> 1234567 Then Error "MEMORY COPY: " + Str$(b(0))
' a 2x1 image: width, height, then RGB121 nibbles (red, white)
ad = Peek(VarAddr img())
Poke Short ad, 2
Poke Short ad + 2, 1
Poke Byte ad + 4, &HF8
CLS
Blit Memory ad, 10, 10
If Pixel(10, 10) <> RGB(RED) Then Error "BLIT MEMORY pixel 0: " + Hex$(Pixel(10, 10))
If Pixel(11, 10) <> RGB(WHITE) Then Error "BLIT MEMORY pixel 1: " + Hex$(Pixel(11, 10))
Print "ok"
