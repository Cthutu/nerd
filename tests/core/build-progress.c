// Exercise the real renderer and normal-output hook in an isolated terminal.
#include <assert.h>
#include <compiler/build/progress.h>
#include <stdatomic.h>
#include <stdio.h>

internal FILE*       report;
internal atomic_bool command_done;
internal int         command_result;

internal void run_command(void* argument)
{
    arena_init(&temp_arena);
    command_result = shell(argument);
    arena_done(&temp_arena);
    atomic_store(&command_done, true);
}

internal void snapshot(cstr label)
{
#if OS_WINDOWS
    HANDLE                     console = GetStdHandle(STD_ERROR_HANDLE);
    CONSOLE_SCREEN_BUFFER_INFO info;
    assert(GetConsoleScreenBufferInfo(console, &info));
    char  text[4096] = {0};
    DWORD read       = 0;
    assert(ReadConsoleOutputCharacterA(
        console, text, sizeof(text) - 1, (COORD){0, 0}, &read));
    fprintf(report,
            "%s cursor=%d,%d\n%.*s\n",
            label,
            info.dwCursorPosition.X,
            info.dwCursorPosition.Y,
            (int)read,
            text);
    fflush(report);
#else
    UNUSED(label);
#endif
}

internal void worker(void* argument)
{
    UNUSED(argument);
    for (u32 i = 0; i < 100; ++i) {
        u32 token = build_progress_task(PROGRESS_PARSE, "parse", s("worker.n"));
        build_progress_complete(token, true);
    }
}

int run(int argc, char** argv)
{
    assert(argc == 3 || argc == 4);
    report = fopen(argv[2], "wb");
    assert(report);
#if OS_WINDOWS
    HANDLE console = CreateFileA("CONOUT$",
                                 GENERIC_READ | GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 NULL,
                                 OPEN_EXISTING,
                                 0,
                                 NULL);
    assert(console != INVALID_HANDLE_VALUE);
    SetStdHandle(STD_ERROR_HANDLE, console);
    SetStdHandle(STD_OUTPUT_HANDLE, console);
    SMALL_RECT window = {0, 0, 79, 24};
    SetConsoleWindowInfo(console, TRUE, &window);
    SetConsoleScreenBufferSize(console, (COORD){80, 40});
    SetConsoleCursorPosition(console, (COORD){0, 0});
    DWORD original_mode;
    GetConsoleMode(console, &original_mode);
#endif
    if (argc == 4) {
        Thread command = {0};
        assert(thread_start(&command, run_command, argv[3]));
        while (!atomic_load(&command_done)) {
            time_sleep_ms(80);
            snapshot("compiling");
        }
        assert(thread_join(&command));
        snapshot("ended");
        fprintf(report, "exit=%d\n", command_result);
        fclose(report);
        return 0;
    }
    build_progress_begin(true);
    u32 token =
        build_progress_task(PROGRESS_CHECK, "check", s("project/main.n"));
    if (strcmp(argv[1], "fast") == 0) {
        build_progress_complete(token, true);
        build_progress_end();
        snapshot("fast");
        fclose(report);
        return 0;
    }
    time_sleep_ms(420);
    snapshot("active");
    if (strcmp(argv[1], "interrupt") == 0) {
        time_sleep_ms(10000);
        return 2;
    }
    Thread workers[4] = {0};
    for (usize i = 0; i < 4; ++i) {
        assert(thread_start(&workers[i], worker, NULL));
    }
    for (usize i = 0; i < 4; ++i) {
        assert(thread_join(&workers[i]));
    }
    build_progress_complete(token, true);
    build_progress_total(PROGRESS_LLVM, 2);
    token = build_progress_task(PROGRESS_LLVM, "emit LLVM", s("module-a.n"));
    build_progress_complete(token, true);
    token = build_progress_task(
        PROGRESS_LLVM, "emit LLVM", s("bad\033[2J\nmodule-b.n"));
    time_sleep_ms(160);
    snapshot("half");
    build_progress_complete(token, true);
    if (strcmp(argv[1], "diagnostic") == 0) {
        eprn("diagnostic must survive");
        time_sleep_ms(160);
        snapshot("diagnostic");
    }
#if OS_WINDOWS
    if (strcmp(argv[1], "resize") == 0) {
        SMALL_RECT narrow = {0, 0, 49, 19};
        SetConsoleWindowInfo(console, TRUE, &narrow);
        SetConsoleScreenBufferSize(console, (COORD){50, 40});
        time_sleep_ms(160);
        snapshot("narrow");
    }
#endif
    build_progress_end();
    snapshot("ended");
#if OS_WINDOWS
    DWORD mode;
    GetConsoleMode(console, &mode);
    assert(mode == original_mode);
#endif
    // Repeated sessions must reset the counts, hook and renderer lifetime.
    build_progress_begin(true);
    build_progress_end();
    fclose(report);
    return 0;
}
