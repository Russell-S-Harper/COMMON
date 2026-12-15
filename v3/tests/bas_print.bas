10 REM PRINT AS BASIC V2 DOES: A SIGN OR SPACE, THEN A SPACE AFTER EACH NUMBER
20 PRINT "A";5;"B":REM #Expect A 5 B
30 PRINT "A";-2.5;"B":REM #Expect A-2.5 B
40 PRINT "A";.5;"B":REM #Expect A .5 B
50 PRINT "A";0;"B":REM #Expect A 0 B
60 PRINT "A";.005;"B":REM #Expect A 5E-03 B
70 PRINT "A";-.01;"B":REM #Expect A-.01 B
80 PRINT "<";1;2;3;">":REM #Expect < 1  2  3 >
90 PRINT "X";:PRINT "Y":REM #Expect XY
100 PRINT:REM #Expect 
110 PRINT CHR$(72);CHR$(73):REM #Expect HI
120 PRINT "A";SPC(3);"B":REM #Expect A   B
130 PRINT "A" "B":REM #Expect AB
140 ?"QUESTION":REM #Expect QUESTION
150 print "lower";7;"!":REM #Expect lower 7 !
160 PRINT "IT'S \ OK":REM #Expect IT'S \ OK
170 A=1:B=2:C=3:D=4:E=5:F=6:G=7:H=8
180 PRINT A;B;C;D;E;F;G;H;".":REM #Expect  1  2  3  4  5  6  7  8 .
