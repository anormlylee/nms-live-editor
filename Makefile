CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -arch arm64 -mmacosx-version-min=12.3
# 先写临时文件再改名替换：游戏运行时重新编译，也不会动到它正在使用的那份模块
all: launch build/nmslive.dylib
launch: src/launch.c
	clang -O2 -Wall -Wextra -arch arm64 -mmacosx-version-min=12.3 -o $@.tmp $<
	mv -f $@.tmp $@
build/nmslive.dylib: src/nmslive.cpp | build
	clang++ $(CXXFLAGS) -fvisibility=hidden -dynamiclib -install_name nmslive.dylib -Wl,-U,_SteamAPI_RunCallbacks -o $@.tmp $<
	mv -f $@.tmp $@
build:
	mkdir -p $@
test: all
	python3 -I test/run.py
.PHONY: all test
