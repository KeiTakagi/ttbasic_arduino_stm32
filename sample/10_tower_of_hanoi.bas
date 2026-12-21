10 REM === TOWER OF HANOI (COMPUTE BENCH & VISUAL DEMO) ===
20 PRINT "=== Tower of Hanoi Benchmark ==="
30 N=8:V=0:CLT:GOSUB 200:T1=TICK()
40 PRINT "[Bench] 8 Disks (";L;" moves): ";
50 IF (@(30)=0)&(@(32)=8) PRINT "PASS (";T1;" ms)":ELSE PRINT "FAIL"
60 N=4:V=1:PRINT "--- Visual Demo (4 Disks, 15 moves) ---"
70 CLT:GOSUB 200:T2=TICK()
80 PRINT "Bench(255mv): ";T1;" ms | Demo(15mv): ";T2;" ms"
90 PRINT "FREE: ";FREE();" B"
100 END
200 L=(1<<N)-1
210 FOR I=0 TO 29:@(I)=0:NEXT I
220 @(30)=N:@(31)=0:@(32)=0
230 FOR I=0 TO N-1:@(I)=N-I:NEXT I
240 S=1:IF (N%2)=1 S=2
250 K=0:IF V=1 GOSUB 400
260 FOR M=1 TO L
270 IF (M%2)=1 F=K:T=(F+S)%3:K=T:GOTO 330
280 P=(K+1)%3:Q=(K+2)%3
290 IF @(30+P)=0 F=Q:T=P:GOTO 330
300 IF @(30+Q)=0 F=P:T=Q:GOTO 330
310 IF @(P*10+@(30+P)-1)<@(Q*10+@(30+Q)-1) F=P:T=Q:GOTO 330
320 F=Q:T=P
330 @(30+F)=@(30+F)-1:D=@(F*10+@(30+F))
340 @(T*10+@(30+T))=D:@(30+T)=@(30+T)+1
350 IF V=0 GOTO 380
360 PRINT "Move ";M;"/";L;": Disk ";D;" ";CHR$(65+F);"->";CHR$(65+T)
370 GOSUB 400
380 NEXT M:RETURN
400 FOR Y=N-1 TO 0 STEP -1
410 FOR P=0 TO 2
420 W=0:IF Y<@(30+P) W=@(P*10+Y)
430 GOSUB 500:NEXT P:PRINT
440 NEXT Y
450 PRINT "   [A]        [B]        [C]"
460 RETURN
500 IF W=0 PRINT "    |     ";:RETURN
510 IF W=1 PRINT "   [=]    ";:RETURN
520 IF W=2 PRINT "  [===]   ";:RETURN
530 IF W=3 PRINT " [=====]  ";:RETURN
540 IF W=4 PRINT "[=======] ";:RETURN
550 RETURN
