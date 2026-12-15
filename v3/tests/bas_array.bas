10 DIM A(5),B(2,3)
20 FOR I=0 TO 5:A(I)=I*I:NEXT
30 PRINT "A";A(0);A(5);".":REM #Expect A 0  25 .
40 FOR I=0 TO 2:FOR J=0 TO 3:B(I,J)=I*10+J:NEXT J,I
50 PRINT "B";B(2,3);B(1,0);B(0,2);".":REM #Expect B 23  10  2 .
60 C(10)=7:PRINT "C";C(10);C(3);".":REM #Expect C 7  0 .
70 A(2.7)=99:PRINT "F";A(2);".":REM #Expect F 99 .
80 S=0:FOR I=0 TO 5:S=S+A(I):NEXT:PRINT "S";S;".":REM #Expect S 150 .
90 A=3:PRINT "SCALAR";A;A(3);".":REM #Expect SCALAR 3  9 .
100 A(5.9)=42:PRINT "T";A(5);".":REM #Expect T 42 .
110 B(2,3.5)=7:PRINT "U";B(2,3);".":REM #Expect U 7 .
120 B(1.9,0)=8:PRINT "V";B(1,0);".":REM #Expect V 8 .
