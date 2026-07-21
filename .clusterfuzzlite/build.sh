#!/bin/bash -eu
# ClusterFuzzLite / OSS-Fuzz build script.
#
# Compile each libFuzzer harness against the whole engine.  $CXXFLAGS already
# carries the sanitizer and coverage instrumentation and $LIB_FUZZING_ENGINE
# supplies main(), so we must not add -fsanitize=fuzzer or a sanitizer here.
lib_srcs=$(find src -name '*.cpp')
for fuzzer in fuzz_match fuzz_replace fuzz_dfa fuzz_set; do
  $CXX $CXXFLAGS -std=gnu++17 -Isrc \
      fuzz/${fuzzer}.cpp $lib_srcs \
      $LIB_FUZZING_ENGINE -o "$OUT/${fuzzer}"
done
