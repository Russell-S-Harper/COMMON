10 REM ^ WITH ANY EXPONENT, THROUGH POW IN THE LIBRARY
20 Y=10:PRINT "R";2^Y;2^-1;3^-1;".":REM #Expect R 1024  .5  .333 .
30 PRINT "R";2^.25;1.5^2.5;5.5^1.5;".":REM #Expect R 1.189  2.756  12.899 .
40 PRINT "R";27^(1/3);10^-2;".":REM #Expect R 2.997  .01 .
50 X=-2:Y=3:PRINT "R";X^Y;X^-Y;".":REM #Expect R-8 -.125 .
60 A=2:Y=.5:PRINT "R";3*A^-A;1+(2+(3+A^Y));".":REM #Expect R .75  7.414 .
70 Z=0:PRINT "R";Z^0;Z^2.5;".":REM #Expect R 1  0 .
80 PRINT "R";(-8)^(1/3);".":REM #ExpectAbort ?ILLEGAL QUANTITY ERROR
