CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -arch arm64 -mmacosx-version-min=12.3
# 先写临时文件再改名替换：游戏运行时重新编译，也不会动到它正在使用的那份模块
all: launch build/nmslive.dylib build/nmsgpu
launch: src/launch.c
	clang -O2 -Wall -Wextra -arch arm64 -mmacosx-version-min=12.3 -o $@.tmp $<
	mv -f $@.tmp $@
STEAM = -Wl,-U,_SteamAPI_RunCallbacks -Wl,-U,_SteamAPI_RegisterCallback -Wl,-U,_SteamAPI_UnregisterCallback -Wl,-U,_SteamInternal_ContextInit
build/nmslive.dylib: src/nmslive.cpp src/looks.h src/gamefiles.cpp src/gamefiles.h build/textinput.o src/textinput.h | build
	clang++ $(CXXFLAGS) -fvisibility=hidden -dynamiclib -install_name nmslive.dylib $(STEAM) -framework AppKit -lcompression -o $@.tmp src/nmslive.cpp src/gamefiles.cpp build/textinput.o
	mv -f $@.tmp $@
build/textinput.o: src/textinput.mm src/textinput.h | build
	clang++ $(CXXFLAGS) -fobjc-arc -fvisibility=hidden -c -o $@ $<
build/nmsgpu: src/gpu.mm src/looks.h | build
	clang++ $(CXXFLAGS) -fobjc-arc -framework Foundation -framework Metal -o $@.tmp $<
	mv -f $@.tmp $@
build:
	mkdir -p $@
test: all
	python3 -I test/run.py
.PHONY: all test
