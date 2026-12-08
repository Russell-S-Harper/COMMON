10 READ A,B,C
20 PRINT "R";A;B;C;".":REM #Expect R 1 -2.5  0 .
30 READ D:PRINT "D";D;".":REM #Expect D 7 .
40 RESTORE:READ E:PRINT "E";E;".":REM #Expect E 1 .
50 DIM X(2):READ X(1),X(2):PRINT "X";X(1);X(2);".":REM #Expect X-2.5  0 .
60 DATA 1, -2.5
70 DATA ,7
80 READ F:PRINT "F";F;".":REM #Expect F 7 .
90 READ G:REM #ExpectAbort ?OUT OF DATA ERROR
