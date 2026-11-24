@rem Context: kai fork, local Windows build (Qt 5.15.2 msvc2019_64 + VS 2022 Build Tools; librecad\src\custom.pro =
@rem          Boost dir, /MP). 2026-11-24 (plans-win card libredwg-ltype-text-dwg): the build_src.bat used before lived
@rem          in a scratchpad that is gone - this one is kept in the repo.
@rem Usage:   scripts\build-kai-win.bat  -> windows\LibreCAD.exe ; last line BUILD_OK or BUILD_FAIL <rc>
@rem Gotchas: only librecad\src (libraries\ and plugins\ are built already); a changed rs_graphicview.h rebuilds ~170 files
@setlocal
@call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
@set PATH=C:\Users\acer\dev\Qt\5.15.2\msvc2019_64\bin;%PATH%
@cd /d "%~dp0..\librecad\src" || exit /b 1
qmake.exe -o Makefile src.pro "CONFIG+=release" || goto fail
nmake /nologo -f Makefile.Release || goto fail
@echo BUILD_OK
@exit /b 0
:fail
@echo BUILD_FAIL %ERRORLEVEL%
@exit /b 1
