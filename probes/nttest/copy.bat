@echo off
md d:\rv\m
copy d:\winnt\system32\m*.dll d:\rv\m > d:\rv\c.txt
d:\rv\flushtest d:\rv 20 >> d:\rv\c.txt
rem fc /b of two folders, only the summary
fc /b d:\winnt\system32\m*.dll d:\rv\m\m*.dll > d:\rv\fc1.txt
find /c "no differences" d:\rv\fc1.txt >> d:\rv\c.txt
find "FC: " d:\rv\fc1.txt | find /v "no differences" >> d:\rv\c.txt
type d:\rv\c.txt
