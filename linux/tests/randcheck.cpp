// The game's rand / srand are Microsoft's (linux/compat/pirates_crt.h): 15 bits, a state a thread, starting at 1.
// Build with --target randcheck and run.
#include <cstdlib>
#include <thread>
#include <cstdio>

static int s_failures;
static void Check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    s_failures += !ok;
}

int main() {
    Check(RAND_MAX == 0x7fff, "RAND_MAX is 0x7fff");
    const int expected[5] = {41, 18467, 6334, 26500, 19169};
    srand(1);
    bool same = true;
    for (int i = 0; i < 5; ++i) {
        int value = rand();
        std::printf("  %d\n", value);
        same &= value == expected[i];
    }
    Check(same, "srand(1) gives 41, 18467, 6334, 26500, 19169");

    srand(12345);
    rand();
    int mainSecond = rand();
    srand(12345);
    rand();  // this thread is one draw after srand(12345) again
    int threadFirst = -1, threadSeeded = -1;
    std::thread other([&] {
        threadFirst = rand();  // a new thread starts at 1
        srand(99);
        threadSeeded = rand();
    });
    other.join();
    Check(threadFirst == 41, "a new thread's first rand is 41 without srand");
    Check(rand() == mainSecond, "another thread's srand and rand do not move this thread's state");
    srand(99);
    Check(threadSeeded == rand(), "srand(99) gives the same draw on any thread");
    return s_failures != 0;
}
