10 REM EXPRESSIONS, PRECEDENCE AND FUNCTIONS
20 PRINT "R";2+3*4;".":REM #Expect R 14 .
30 PRINT "R";-2^2;".":REM #Expect R-4 .
40 PRINT "R";2^3^2;".":REM #Expect R 64 .
50 PRINT "R";(2+3)*4;".":REM #Expect R 20 .
60 PRINT "R";7/2;".":REM #Expect R 3.5 .
70 PRINT "R";10/3;".":REM #Expect R 3.333 .
80 PRINT "R";INT(-2.5);INT(2.7);".":REM #Expect R-3  2 .
90 PRINT "R";ABS(-3);ABS(4);".":REM #Expect R 3  4 .
100 PRINT "R";SGN(-7);SGN(0);SGN(5);".":REM #Expect R-1  0  1 .
110 PRINT "R";SQR(16);SQR(2);2^.5;".":REM #Expect R 4  1.414  1.414 .
120 PRINT "R";3>2;3<2;2=2;2<>2;".":REM #Expect R-1  0 -1  0 .
130 A=5:PRINT "R";A*2;-A;--3;".":REM #Expect R 10 -5  3 .
140 PRINT "R";1E3;1.5E-2;$FF;%101;".":REM #Expect R 1000  .015  255  5 .
150 PRINT "R";3.14159;".":REM #Expect R 3.142 .
160 REM #Warning 3.14159 rounds to 3.142
170 PRINT "R";(1<2)+(2<3);".":REM #Expect R-2 .
180 B=2:PRINT "R";B^0;B^1;B^3;".":REM #Expect R 1  2  8 .
190 PRINT "R";5-2-1;8/4/2;".":REM #Expect R 2  1 .
200 PRINT "R";1/3*3;".":REM #Expect R .999 .
210 PRINT "R";NOT 1=2;".":REM #Expect R-1 .
220 C=-4:PRINT "R";-C^2;".":REM #Expect R-16 .
230 PRINT "R";2<=2;3>=4;1=<1;2=>3;1><1;".":REM #Expect R-1  0 -1  0  0 .
