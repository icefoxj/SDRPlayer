// Runs every TEST (or those whose name contains argv[1]).
//
//   g++ -std=c++14 -O2 -Icore/src core/src/*.cpp core/test/*.cpp -o tests && ./tests

#include <string.h>

#include "check.h"

int main(int argc, char** argv){
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int run = 0;
    for (const check::Test& t : check::registry()){
        if (filter && !strstr(t.name, filter)) continue;
        const int before = check::failures();
        printf("%s\n", t.name);
        t.fn();
        if (check::failures() != before) printf("  -> FAILED\n");
        run++;
    }
    printf("\n%d tests, %d checks, %d failures\n", run, check::checks(), check::failures());
    return check::failures() ? 1 : 0;
}
