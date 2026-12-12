' REDIM takes an argument longer than a variable name: the name and its dimensions
Dim integer_array_name%(2)
Dim first_dimension_size% = 4, second_dimension_size% = 3
ReDim integer_array_name%(first_dimension_size% + second_dimension_size% - 1)
integer_array_name%(6) = 42
Print Bound(integer_array_name%(), 1); integer_array_name%(6)
If Bound(integer_array_name%(), 1) <> 6 Then Error "REDIM bound"
