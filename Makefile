CXX      ?= clang++
CXXSTD   ?= -std=c++17
WARN     := -Wall -Wextra -Wno-unused-parameter
OPT      ?= -O2 -g
INCLUDES := -Isrc

SRC := $(wildcard src/*.cpp)
OBJ := $(patsubst src/%.cpp,build/%.o,$(SRC))

CXXFLAGS := $(CXXSTD) $(WARN) $(OPT) $(INCLUDES)

# Address/UB sanitizer flags, shared by the fuzz target and the checked tests.
SAN := -fsanitize=address,undefined -fno-omit-frame-pointer

.PHONY: all cli fuzz tests clean

all: hati

build:
	@mkdir -p build

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/main.o: cli/main.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

hati: $(OBJ) build/main.o
	$(CXX) $(CXXFLAGS) $^ -o $@

cli: hati

# libFuzzer + ASan/UBSan entry points, one per subsystem.
fuzz: fuzz/fuzz_match.cpp fuzz/fuzz_replace.cpp fuzz/fuzz_dfa.cpp fuzz/fuzz_set.cpp $(SRC)
	$(CXX) $(CXXSTD) $(WARN) -O1 -g $(SAN) -fsanitize=fuzzer $(INCLUDES) \
		fuzz/fuzz_match.cpp $(SRC) -o hati-fuzz-match
	$(CXX) $(CXXSTD) $(WARN) -O1 -g $(SAN) -fsanitize=fuzzer $(INCLUDES) \
		fuzz/fuzz_replace.cpp $(SRC) -o hati-fuzz-replace
	$(CXX) $(CXXSTD) $(WARN) -O1 -g $(SAN) -fsanitize=fuzzer $(INCLUDES) \
		fuzz/fuzz_dfa.cpp $(SRC) -o hati-fuzz-dfa
	$(CXX) $(CXXSTD) $(WARN) -O1 -g $(SAN) -fsanitize=fuzzer $(INCLUDES) \
		fuzz/fuzz_set.cpp $(SRC) -o hati-fuzz-set

# Deterministic regression driver, built under the sanitizers.
tests: tests/run_tests.cpp $(SRC)
	$(CXX) $(CXXSTD) $(WARN) -O1 -g $(SAN) $(INCLUDES) \
		tests/run_tests.cpp $(SRC) -o hati-tests
	./hati-tests

clean:
	rm -rf build hati hati-tests hati-fuzz-match hati-fuzz-replace hati-fuzz-dfa hati-fuzz-set
