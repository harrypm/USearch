@echo off
rem Times a whole-drive index of C: from the NTFS master file table. Run as administrator.
set PATH=C:\msys64\ucrt64\bin;%PATH%
cd /d "%~dp0build-ucrt"
echo === MFT read of C:\ === > "%~dp0bench-mft.log"
usearch-cli.exe --root C:\ --stats --count "ext:dll" >> "%~dp0bench-mft.log" 2>&1
echo === MFT test === >> "%~dp0bench-mft.log"
tests\tst_ntfs.exe >> "%~dp0bench-mft.log" 2>&1
echo exit %ERRORLEVEL% >> "%~dp0bench-mft.log"
