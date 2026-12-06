// The shared library that dynamic_library_test.cpp loads. Its functions have C linkage so that their exported
// names are not decorated; the build exports them on every OS without a macro here (see CMakeLists.txt).

extern "C" {

int teserraTestAdd(int left, int right) {
    return left + right;
}

int teserraTestAnswer = 42;

} // extern "C"
