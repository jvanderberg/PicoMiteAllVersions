' A 1-pixel CIRCLE outline stretched by an aspect above 1 stays joined: every
' column across the top half has a lit pixel, including at the 45 degree point
Dim integer gaps, cx, cy, r, x, y, hit, half, k
Dim float asp(3) = (1.0, 1.5, 2.0, 3.0)
cx = 160 : cy = 120
For k = 0 To 3
  For r = 3 To 40 Step 37 \ 6
    CLS
    Circle cx, cy, r, 1, asp(k), RGB(WHITE)
    half = Int(r * asp(k))
    gaps = 0
    For x = cx - half To cx + half
      hit = 0
      For y = cy - r To cy
        If Pixel(x, y) <> 0 Then hit = 1 : Exit For
      Next
      If hit = 0 Then gaps = gaps + 1
    Next
    If gaps <> 0 Then Error Str$(gaps) + " empty columns, r" + Str$(r) + " aspect" + Str$(asp(k))
  Next
Next
Print "ok"
