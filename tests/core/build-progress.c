// Exercise the real renderer and normal-output hook in an isolated terminal.
#include <assert.h>
#include <compiler/build/progress.h>
#include <stdatomic.h>
#include <stdio.h>

internal FILE*       report;
internal atomic_bool command_done;
internal int         command_result;
internal atomic_uint workers_ready;
internal atomic_bool workers_release;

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
    WCHAR cells[4096] = {0};
    char  text[16384] = {0};
    DWORD read        = 0;
    assert(ReadConsoleOutputCharacterW(
        console, cells, 4095, (COORD){0, 0}, &read));
    int bytes = WideCharToMultiByte(
        CP_UTF8, 0, cells, (int)read, text, sizeof(text), NULL, NULL);
    fprintf(report,
            "%s cursor=%d,%d\n%.*s\n",
            label,
            info.dwCursorPosition.X,
            info.dwCursorPosition.Y,
            bytes,
            text);
    WORD attributes[4096];
    assert(ReadConsoleOutputAttribute(
        console, attributes, 4096, (COORD){0, 0}, &read));
    unsigned colours = 0;
    for (DWORD i = 0; i < read; ++i) {
        colours |= 1u << (attributes[i] & 15);
    }
    fprintf(report, "colours=%04x\n", colours);
    fflush(report);
#else
    UNUSED(label);
#endif
}

internal void worker(void* argument)
{
    u32 token = build_progress_task(PROGRESS_PARSE, "parse", s(argument));
    atomic_fetch_add(&workers_ready, 1);
    while (!atomic_load(&workers_release)) {
        time_sleep_ms(1);
    }
    build_progress_complete(token, true);
    for (u32 i = 0; i < 99; ++i) {
        token = build_progress_task(PROGRESS_PARSE, "parse", s(argument));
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
    u32 worker_count = strcmp(argv[1], "crowded") == 0 ? 12 : 4;
    build_progress_begin(true, worker_count);
    build_progress_dependency(s("project/main.n"), s("project/editor.n"));
    build_progress_dependency(s("project/editor.n"), s("project/文書.n"));
    build_progress_dependency(s("project/文書.n"),
                              s("project/main.n")); // Never form a cycle.
    u32 token =
        build_progress_task(PROGRESS_CHECK, "check", s("project/editor.n"));
    char detail[] = "layout_文書";
    build_progress_detail(s(detail));
    memset(detail, 'x', sizeof(detail) - 1); // The renderer must own its copy.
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
    build_progress_complete(token, true);
    Thread workers[12] = {0};
    char   paths[12][64];
    for (u32 i = 0; i < worker_count; ++i) {
        if (i == 0) {
            snprintf(paths[i], sizeof(paths[i]), "project/文書.n");
        } else {
            snprintf(paths[i], sizeof(paths[i]), "project/worker-%02u.n", i);
        }
        build_progress_dependency(s("project/editor.n"), s(paths[i]));
        assert(thread_start(&workers[i], worker, (void*)paths[i]));
    }
    while (atomic_load(&workers_ready) != worker_count) {
        time_sleep_ms(1);
    }
    time_sleep_ms(160);
    snapshot("parallel");
    if (worker_count > 4) {
        time_sleep_ms(2200);
        snapshot("rotated");
    }
    atomic_store(&workers_release, true);
    for (usize i = 0; i < worker_count; ++i) {
        assert(thread_join(&workers[i]));
    }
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
    build_progress_begin(true, 4);
    build_progress_end();
    fclose(report);
    return 0;
}
