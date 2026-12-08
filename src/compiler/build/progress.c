// A bounded, allocation-free snapshot of compiler work. Only the renderer
// writes the panel; compiler workers publish events under the output lock.
#include <compiler/build/progress.h>

#include <stdio.h>
#if OS_POSIX
#    include <errno.h>
#    include <sys/ioctl.h>
// core's fatal-error helper is named kill; only raise/sigaction are used here.
#    define kill posix_kill_declaration
#    include <signal.h>
#    undef kill
#    include <time.h>
#endif

#define PROGRESS_ROWS 5
#define PROGRESS_TASKS 512

extern Mutex g_output_mutex;

typedef struct {
    bool          active;
    ProgressStage stage;
    TimePoint     started;
    char          action[64];
    char          path[256];
} ProgressTask;

internal struct {
    // running changes only outside compiler worker lifetimes.
    bool          running, stop, suspended, visible, colour;
    Thread        renderer;
    Condition     wake;
    TimePoint     started;
    ProgressTask  tasks[PROGRESS_TASKS];
    usize         completed[PROGRESS_STAGE_COUNT];
    usize         totals[PROGRESS_STAGE_COUNT];
    ProgressStage stage;
#if OS_WINDOWS
    HANDLE handle;
    DWORD  old_mode;
#else
    struct sigaction old_interrupt, old_terminate;
#endif
} progress;

internal void progress_suspend(void);

#if OS_WINDOWS
internal BOOL WINAPI progress_interrupt(DWORD event)
{
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) {
        return FALSE;
    }
    mutex_lock(&g_output_mutex);
    progress_suspend();
    SetConsoleMode(progress.handle, progress.old_mode);
    mutex_unlock(&g_output_mutex);
    return FALSE; // Preserve the normal console termination behaviour.
}
#else
internal volatile sig_atomic_t progress_signal;
internal void                  progress_interrupt(int signal_number)
{
    progress_signal = signal_number;
}
#endif

internal void progress_write(cstr text)
{
    usize remaining = strlen(text);
    while (remaining) {
#if OS_WINDOWS
        DWORD written = 0;
        if (!WriteFile(
                progress.handle, text, (DWORD)remaining, &written, NULL) ||
            !written) {
            return;
        }
#else
        ssize_t written = write(STDERR_FILENO, text, remaining);
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            return;
        }
#endif
        text += written;
        remaining -= written;
    }
}

internal void progress_clear(void)
{
    if (!progress.visible) {
        return;
    }
    // The cursor stays at the panel's origin. Clear its tail as well: terminal
    // reflow can turn five old rows into more rows after a width reduction.
    progress_write("\r\033[J");
    progress.visible = false;
}

// Once normal output starts, leave its cursor and diagnostics alone.
internal void progress_suspend(void)
{
    progress_clear();
    progress.suspended = true;
}

internal u32 progress_width(void)
{
#if OS_WINDOWS
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!GetConsoleScreenBufferInfo(progress.handle, &info) ||
        info.srWindow.Bottom - info.srWindow.Top < PROGRESS_ROWS + 1) {
        return 0;
    }
    return (u32)(info.srWindow.Right - info.srWindow.Left + 1);
#else
    struct winsize size = {0};
    if (ioctl(STDERR_FILENO, TIOCGWINSZ, &size) ||
        size.ws_row < PROGRESS_ROWS + 2) {
        return 0;
    }
    return size.ws_col;
#endif
}

// ASCII labels are deliberately cell-safe, including hostile filenames,
// control bytes, invalid UTF-8 and terminals with ambiguous character widths.
internal void progress_copy(char* dest, usize capacity, string source)
{
    usize length = source.count < capacity - 1 ? source.count : capacity - 1;
    usize offset = source.count - length;
    for (usize i = 0; i < length; ++i) {
        u8 c    = source.data[offset + i];
        dest[i] = c >= 32 && c < 127 ? (char)c : '?';
    }
    dest[length] = 0;
    if (offset && length >= 3) {
        memcpy(dest, "...", 3);
    }
}

internal void progress_line(char* line, u32 width, bool accent)
{
    usize length = strlen(line);
    if (length >= width) {
        line[width - 1] = 0;
    }
    progress_write("\r\033[2K");
    if (accent && progress.colour) {
        progress_write("\033[36m");
    }
    progress_write(line);
    if (accent && progress.colour) {
        progress_write("\033[0m");
    }
    progress_write("\n");
}

internal void progress_draw(void)
{
    u32 width = progress_width();
    if (width < 40) {
        progress_clear();
        return;
    }
    if (width > 240) {
        width = 240;
    }
    progress_clear();
    TimePoint now    = time_now();
    u64 milliseconds = time_duration_to_ms(time_elapsed(progress.started, now));
    usize active     = 0;
    for (usize i = 0; i < PROGRESS_TASKS; ++i) {
        active += progress.tasks[i].active;
    }
    char line[1024];
    snprintf(line,
             sizeof(line),
             " [o-o] nerd  %c  %.1fs  |  %zu active",
             "|/-\\"[(milliseconds / 100) % 4],
             milliseconds / 1000.0,
             active);
    progress_line(line, width, true);

    snprintf(line,
             sizeof(line),
             " done  parse %zu  check %zu  HIR %zu  LLVM %zu",
             progress.completed[PROGRESS_PARSE],
             progress.completed[PROGRESS_CHECK],
             progress.completed[PROGRESS_HIR],
             progress.completed[PROGRESS_LLVM]);
    progress_line(line, width, false);

    // The newest tasks are the most specific when import checks nest.
    usize chosen[2] = {PROGRESS_TASKS, PROGRESS_TASKS};
    for (usize i = 0; i < PROGRESS_TASKS; ++i) {
        if (!progress.tasks[i].active) {
            continue;
        }
        if (chosen[0] == PROGRESS_TASKS ||
            progress.tasks[i].started >= progress.tasks[chosen[0]].started) {
            chosen[1] = chosen[0];
            chosen[0] = i;
        } else if (chosen[1] == PROGRESS_TASKS ||
                   progress.tasks[i].started >=
                       progress.tasks[chosen[1]].started) {
            chosen[1] = i;
        }
    }
    for (usize row = 0; row < 2; ++row) {
        if (chosen[row] == PROGRESS_TASKS) {
            snprintf(line,
                     sizeof(line),
                     "%s",
                     row == 0 ? " preparing next stage" : "");
        } else {
            ProgressTask* task   = &progress.tasks[chosen[row]];
            // Keep the tail of long paths visible instead of clipping the
            // filename.
            usize         budget = width > strlen(task->action) + 14
                                       ? width - strlen(task->action) - 14
                                       : 8;
            char          path[256];
            progress_copy(path,
                          budget < sizeof(path) ? budget : sizeof(path),
                          s(task->path));
            snprintf(line,
                     sizeof(line),
                     " > %s  %s  %.1fs",
                     task->action,
                     path,
                     time_secs(time_elapsed(task->started, now)));
        }
        progress_line(line, width, false);
    }
    usize total = progress.totals[progress.stage];
    usize done  = progress.completed[progress.stage];
    char  bar[21];
    for (usize i = 0; i < 20; ++i) {
        bar[i] =
            total ? (i < (done > total ? total : done) * 20 / total ? '=' : '.')
                  : (i == (milliseconds / 100) % 20 ? '>' : '.');
    }
    bar[20] = 0;
    if (total) {
        snprintf(line,
                 sizeof(line),
                 " [%s] %zu/%zu %s modules",
                 bar,
                 done,
                 total,
                 progress.stage == PROGRESS_HIR ? "HIR" : "LLVM");
    } else {
        snprintf(line,
                 sizeof(line),
                 " [%s] working%s",
                 bar,
                 active > 2 ? " (more tasks active)" : "");
    }
    progress_line(line, width, true);
    progress_write("\r\033[5A");
    progress.visible = true;
}

internal void progress_render(void* argument)
{
    UNUSED(argument);
    for (;;) {
        mutex_lock(&g_output_mutex);
#if OS_POSIX
        if (progress_signal) {
            int signal_number = progress_signal;
            progress_signal   = 0;
            progress_suspend();
            sigaction(SIGINT, &progress.old_interrupt, NULL);
            sigaction(SIGTERM, &progress.old_terminate, NULL);
            mutex_unlock(&g_output_mutex);
            raise(signal_number);
            return;
        }
#endif
        if (progress.stop) {
            mutex_unlock(&g_output_mutex);
            return;
        }
        if (!progress.suspended && time_duration_to_ms(time_elapsed(
                                       progress.started, time_now())) >= 250) {
            progress_draw();
        }
#if OS_WINDOWS
        SleepConditionVariableCS(&progress.wake, &g_output_mutex, 80);
#else
        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_nsec += 80000000;
        if (deadline.tv_nsec >= 1000000000) {
            deadline.tv_nsec -= 1000000000;
            ++deadline.tv_sec;
        }
        pthread_cond_timedwait(&progress.wake, &g_output_mutex, &deadline);
#endif
        mutex_unlock(&g_output_mutex);
    }
}

void build_progress_begin(bool enabled)
{
    cstr setting = getenv("NERD_PROGRESS");
    cstr term    = getenv("TERM");
    if (!enabled || progress.running ||
        (setting && strcmp(setting, "0") == 0) || getenv("CI") ||
        getenv("NERD_PROFILE") || getenv("NERD_MEMORY_PROFILE") ||
        (term && strcmp(term, "dumb") == 0)) {
        return;
    }
    progress = (typeof(progress)){0};
#if OS_WINDOWS
    progress.handle = GetStdHandle(STD_ERROR_HANDLE);
    if (!GetConsoleMode(progress.handle, &progress.old_mode)) {
        return;
    }
    if (!SetConsoleMode(progress.handle,
                        progress.old_mode |
                            ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
        return;
    }
#else
    if (!isatty(STDERR_FILENO) || !term || !term[0]) {
        return;
    }
#endif
    progress.colour  = getenv("NO_COLOR") == NULL;
    progress.started = time_now();
    if (!condition_init(&progress.wake)) {
#if OS_WINDOWS
        SetConsoleMode(progress.handle, progress.old_mode);
#endif
        return;
    }
    progress.running = true;
#if OS_WINDOWS
    SetConsoleCtrlHandler(progress_interrupt, TRUE);
#else
    progress_signal          = 0;
    struct sigaction handler = {0};
    handler.sa_handler       = progress_interrupt;
    sigemptyset(&handler.sa_mask);
    sigaction(SIGINT, &handler, &progress.old_interrupt);
    sigaction(SIGTERM, &handler, &progress.old_terminate);
#endif
    mutex_lock(&g_output_mutex);
    output_before_write = progress_suspend;
    mutex_unlock(&g_output_mutex);
    if (!thread_start(&progress.renderer, progress_render, NULL)) {
        build_progress_end();
    }
}

void build_progress_end(void)
{
    if (!progress.running) {
        return;
    }
    mutex_lock(&g_output_mutex);
    progress.stop = true;
    progress_clear();
    output_before_write = NULL;
    condition_signal(&progress.wake);
    mutex_unlock(&g_output_mutex);
    thread_join(&progress.renderer);
    condition_done(&progress.wake);
#if OS_WINDOWS
    SetConsoleCtrlHandler(progress_interrupt, FALSE);
    SetConsoleMode(progress.handle, progress.old_mode);
#else
    sigaction(SIGINT, &progress.old_interrupt, NULL);
    sigaction(SIGTERM, &progress.old_terminate, NULL);
    if (progress_signal) {
        int signal_number = progress_signal;
        progress_signal   = 0;
        raise(signal_number);
    }
#endif
    progress.running = false;
}

u32 build_progress_task(ProgressStage stage, cstr action, string path)
{
    if (!progress.running) {
        return 0;
    }
    mutex_lock(&g_output_mutex);
    u32 token = 0;
    for (u32 i = 0; i < PROGRESS_TASKS; ++i) {
        if (!progress.tasks[i].active) {
            ProgressTask* task = &progress.tasks[i];
            task->active       = true;
            task->stage        = stage;
            task->started      = time_now();
            progress_copy(task->action, sizeof(task->action), s(action));
            progress_copy(task->path, sizeof(task->path), path);
            progress.stage = stage;
            token          = i + 1;
            break;
        }
    }
    mutex_unlock(&g_output_mutex);
    return token;
}

void build_progress_complete(u32 token, bool success)
{
    if (!token) {
        return;
    }
    mutex_lock(&g_output_mutex);
    ProgressTask* task = &progress.tasks[token - 1];
    progress.completed[task->stage] += success;
    task->active = false;
    mutex_unlock(&g_output_mutex);
}

void build_progress_total(ProgressStage stage, usize total)
{
    if (!progress.running) {
        return;
    }
    mutex_lock(&g_output_mutex);
    progress.totals[stage] = total;
    mutex_unlock(&g_output_mutex);
}
