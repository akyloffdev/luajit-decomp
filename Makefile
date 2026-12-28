CC ?= cc
CFLAGS := -std=c11 -O2 -Wall -Wextra -Wshadow -Wformat=2 -Werror -Icsrc
ifeq ($(OS),Windows_NT)
EXE := .exe
LDFLAGS := -lshell32
else
EXE :=
LDFLAGS := -lm
endif

CORE := csrc/common.c csrc/lj_parser.c csrc/lj_cfg.c csrc/lj_ir.c csrc/lj_emit.c

.PHONY: all clean test asan

all: build/luac_decomp$(EXE) build/luac_diag$(EXE)

build:
	mkdir -p build

build/luac_decomp$(EXE): $(CORE) csrc/main.c | build
	$(CC) $(CFLAGS) $(CORE) csrc/main.c -o $@ $(LDFLAGS)

build/luac_diag$(EXE): $(CORE) csrc/diag_main.c | build
	$(CC) $(CFLAGS) $(CORE) csrc/diag_main.c -o $@ $(LDFLAGS)

build/test_c_unit$(EXE): $(CORE) tests/test_c_unit.c | build
	$(CC) $(CFLAGS) $(CORE) tests/test_c_unit.c -o $@ $(LDFLAGS)

test: all build/test_c_unit$(EXE)
	./build/test_c_unit$(EXE)
	ruff check .
	pytest -q

asan: | build
	$(CC) $(CFLAGS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(CORE) tests/test_c_unit.c -o build/test_c_unit_asan$(EXE) $(LDFLAGS)
	./build/test_c_unit_asan$(EXE)

clean:
	rm -rf build
