@echo off
setlocal
set "classes=HKCU\Software\Classes"
set "type=ATHENA.Player.Slideshow"
reg add "%classes%\%type%" /ve /d "ATHENA Player slideshow" /f >nul || exit /b 1
reg add "%classes%\%type%\DefaultIcon" /ve /d "\"%~dp0athena-player.exe\",0" /f >nul || exit /b 1
reg add "%classes%\%type%\shell\open\command" /ve /d "\"%~dp0athena-player.exe\" \"%%1\"" /f >nul || exit /b 1
reg add "%classes%\.atp" /ve /d "%type%" /f >nul || exit /b 1
reg add "%classes%\.atp" /v "Content Type" /d "application/x-athena-atp" /f >nul || exit /b 1
reg add "%classes%\.atp\OpenWithProgids" /v "%type%" /t REG_NONE /f >nul || exit /b 1
reg add "%classes%\MIME\Database\Content Type\application/x-athena-atp" /v Extension /d ".atp" /f >nul || exit /b 1
