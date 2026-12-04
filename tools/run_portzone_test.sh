#!/bin/sh
# rehatched-nx: builds and runs app/tests/portzone_achievements_test.cpp, the offline check of the names.toml the port
# writes for PortZone (app/src/portzone_achievements.cpp, issue #2). Needs a C++23 host compiler and nothing else: no
# cmake, no devkitPro, no copy of the game. The test prints each check and exits non-zero on a failure.
#   tools/run_portzone_test.sh [extra compiler flags]
# CXX (env) names the compiler; g++ by default.
set -e
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
: "${CXX:=g++}"
mkdir -p out/tests
OUT=out/tests/portzone_achievements_test

# -DNDEBUG as the console build has it: the XDBF parser's assert_true then compiles away, the form the port ships.
# toml++ is here only to parse what the port writes; its deprecated literal operators are not this port's problem.
"$CXX" -std=c++23 -O1 -DNDEBUG -Wall -Wextra -Wno-deprecated-literal-operator \
    -Isdk/include \
    -Isdk/thirdparty/fmt/include \
    -Isdk/thirdparty/spdlog/include \
    -Isdk/thirdparty/tomlplusplus/include \
    -Isdk/thirdparty/simde \
    -Isdk/thirdparty \
    -Iapp/src \
    app/tests/portzone_achievements_test.cpp \
    app/src/portzone_achievements.cpp \
    sdk/src/system/util/xdbf_utils.cpp \
    sdk/thirdparty/fmt/src/format.cc \
    -o "$OUT" "$@"

exec "./$OUT"
