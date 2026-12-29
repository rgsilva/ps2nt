@echo off
ver > d:\rv\r.txt
fc /b d:\winnt\system32\m*.dll d:\rv\m\m*.dll > d:\rv\fc2.txt
find /c "no differences" d:\rv\fc2.txt >> d:\rv\r.txt
chkdsk d: >> d:\rv\r.txt
chkdsk c: >> d:\rv\r.txt
type d:\rv\r.txt
