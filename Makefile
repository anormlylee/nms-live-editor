CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -arch arm64 -mmacosx-version-min=12.3
all: launch build/nmslive.dylib
launch: src/launch.c
	clang -O2 -Wall -Wextra -arch arm64 -mmacosx-version-min=12.3 -o $@ $<
build/nmslive.dylib: src/nmslive.cpp | build
	clang++ $(CXXFLAGS) -fvisibility=hidden -dynamiclib -Wl,-U,_SteamAPI_RunCallbacks -o $@ $<
build:
	mkdir -p $@
test: all
	python3 -I test/run.py
.PHONY: all test
