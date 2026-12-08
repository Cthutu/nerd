// Test opt substitute: delay deterministically, then copy IR or fail. This
// tests progress during a child tool without depending on optimisation speed.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#    include <windows.h>
#else
#    include <time.h>
#endif

int main(int argc, char** argv)
{
#ifdef _WIN32
    Sleep(650);
#else
    nanosleep(&(struct timespec){.tv_nsec = 650000000}, NULL);
#endif
    if (getenv("NERD_PROGRESS_TOOL_FAIL")) {
        fputs("synthetic opt failure\n", stderr);
        return 1;
    }
    const char* output = NULL;
    for (int i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "-o") == 0) {
            output = argv[i + 1];
        }
    }
    if (!output || argc < 2) {
        return 2;
    }
    FILE* input  = fopen(argv[argc - 1], "rb");
    FILE* target = fopen(output, "wb");
    if (!input || !target) {
        return 3;
    }
    char   buffer[4096];
    size_t size;
    while ((size = fread(buffer, 1, sizeof(buffer), input)) != 0) {
        if (fwrite(buffer, 1, size, target) != size) {
            return 4;
        }
    }
    int failed = ferror(input);
    fclose(input);
    return fclose(target) || failed;
}
