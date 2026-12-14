# Cross-compile on Linux/macOS with mingw-w64:  sudo apt install gcc-mingw-w64-x86-64
# (on MSYS2 use:  make CC=gcc WINDRES=windres)
CC      = x86_64-w64-mingw32-gcc
WINDRES = x86_64-w64-mingw32-windres
CFLAGS  = -municode -mwindows -O2 -s -static -Wall
LIBS    = -luser32 -lgdi32 -lshell32 -ladvapi32

all: MousePosition.exe

build/app_res.o: src/app.rc assets/app.ico
	@mkdir -p build
	$(WINDRES) src/app.rc -O coff -o $@

MousePosition.exe: src/main.c build/app_res.o
	$(CC) $(CFLAGS) -o $@ src/main.c build/app_res.o $(LIBS)

clean:
	rm -rf build MousePosition.exe
.PHONY: all clean
