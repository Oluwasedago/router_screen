# Host tests (PC)

Unit tests for the TR-064 client (`firmware/lib/tr064`) and the model layer
(`firmware/lib/model`), plus integration tests that run the client against the
mock router. Needs any C++17 compiler. No other dependencies.

> Status: builds cleanly with `-Wall -Wextra` with zig c++ (clang) on Windows and
> g++ in CI; all unit tests and mock tests pass. Not built with MSVC. The same
> libraries run on the board in `firmware/app`.

## Build

From the repository root.

No compiler installed? `pip install ziglang` gives you clang as `python -m ziglang c++`;
use it in place of `g++` below (with `-lws2_32` on Windows).

GCC or Clang (Linux, macOS, MSYS2/MinGW):

```sh
mkdir -p build
g++ -std=c++17 -Wall -Wextra -O1 \
  -I firmware/lib/tr064/src -I firmware/lib/model/src -I tests/host \
  firmware/lib/tr064/src/*.cpp firmware/lib/model/src/*.cpp tests/host/*.cpp \
  -o build/test_host            # add -lws2_32 on Windows (MinGW)
```

MSVC (Developer Command Prompt):

```bat
mkdir build
cl /std:c++17 /EHsc /W4 /I firmware\lib\tr064\src /I firmware\lib\model\src /I tests\host ^
  firmware\lib\tr064\src\*.cpp firmware\lib\model\src\*.cpp tests\host\*.cpp ^
  /Fe:build\test_host.exe ws2_32.lib
```

## Run

Unit tests only:

```sh
build/test_host
```

Against the mock (the timings in the test expect these flags):

```sh
python tools/mock_router/mock_router.py --reboot-secs 2 --busy-secs 1 --wan-sync-secs 1 --silent-hold 2 --quiet &
build/test_host 127.0.0.1 49000
```

The mock's own tests (Python only):

```sh
python -m unittest discover -s tools/mock_router
```
