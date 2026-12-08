// Expose POSIX signal and clock APIs before core includes system headers.
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#    define _POSIX_C_SOURCE 200809L
#endif

// A bounded, allocation-free snapshot of compiler work. Only the renderer
// writes the panel; compiler workers publish events under the output lock.
#include <compiler/build/progress.h>
#include <unicode/unicode.h>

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

#define PROGRESS_ROWS 11
#define PROGRESS_MODULES 1024
#define PROGRESS_TASKS 512

extern Mutex g_output_mutex;

typedef struct {
    bool          active;
    ProgressStage stage;
    TimePoint     started;
    char          action[64];
    char          detail[96];
    char          path[256];
    u32           lane, previous, module;
} ProgressTask;
typedef struct {
    u64           key;
    char          path[512];
    u32           parent, task;
    TimePoint     finished;
    ProgressStage stage;
    bool          seen, success;
} ProgressModule;
internal thread_local u32 progress_current;

internal struct {
    // running changes only outside compiler worker lifetimes.
    bool           running, stop, suspended, visible, colour;
    Thread         renderer;
    Condition      wake;
    TimePoint      started;
    ProgressTask   tasks[PROGRESS_TASKS];
    usize          completed[PROGRESS_STAGE_COUNT];
    usize          totals[PROGRESS_STAGE_COUNT];
    ProgressStage  stage;
    ProgressModule modules[PROGRESS_MODULES];
    u32            module_count, jobs, rows;
    bool           modules_omitted;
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
    // reflow can turn the old panel into more rows after a width reduction.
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
    u32 width, height;
#if OS_WINDOWS
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!GetConsoleScreenBufferInfo(progress.handle, &info)) {
        return 0;
    }
    width  = (u32)(info.srWindow.Right - info.srWindow.Left + 1);
    height = (u32)(info.srWindow.Bottom - info.srWindow.Top + 1);
#else
    struct winsize size = {0};
    if (ioctl(STDERR_FILENO, TIOCGWINSZ, &size)) {
        return 0;
    }
    width  = size.ws_col;
    height = size.ws_row;
#endif
    if (height < 7) {
        return 0;
    }
    progress.rows = height - 2 < PROGRESS_ROWS ? height - 2 : PROGRESS_ROWS;
    return width;
}

// Keep complete UTF-8 scalars and terminal cell widths. Strip control and
// directional formatting characters so filenames cannot move or spoof the UI.
internal void progress_copy(char* dest, usize capacity, string source)
{
    usize offset = 0, used = 0;
    if (source.count >= capacity) {
        offset = source.count - capacity + 4;
        while (offset < source.count && (source.data[offset] & 0xc0) == 0x80) {
            ++offset;
        }
        memcpy(dest, "...", 3);
        used = 3;
    }
    while (offset < source.count) {
        usize bytes;
        unicode_utf8_char_cell_width(
            (string){source.data + offset, source.count - offset}, &bytes);
        u32 cp = source.data[offset];
        if (bytes > 1) {
            cp &= (1u << (7 - bytes)) - 1;
            for (usize j = 1; j < bytes; ++j) {
                cp = (cp << 6) | (source.data[offset + j] & 63);
            }
        }
        bool unsafe =
            (bytes == 1 && cp >= 128) || cp < 32 || (cp >= 127 && cp < 160) ||
            (cp >= 0x202a && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069) ||
            (cp >= 0x200b && cp <= 0x200f);
        usize count = unsafe ? 1 : bytes;
        if (used + count >= capacity) {
            break;
        }
        if (unsafe) {
            dest[used++] = '?';
        } else {
            memcpy(dest + used, source.data + offset, bytes);
            used += bytes;
        }
        offset += bytes;
    }
    dest[used] = 0;
}

internal u32 progress_module(string path)
{
    if (!path.count) {
        return U32_MAX;
    }
    u64 key = 14695981039346656037ull;
    for (usize i = 0; i < path.count; ++i) {
        u8 c = path.data[i] == '\\' ? '/' : path.data[i];
#if OS_WINDOWS
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        }
#endif
        key = (key ^ c) * 1099511628211ull;
    }
    for (u32 i = 0; i < progress.module_count; ++i) {
        if (progress.modules[i].key == key) {
            return i;
        }
    }
    if (progress.module_count == PROGRESS_MODULES) {
        progress.modules_omitted = true;
        return U32_MAX;
    }
    u32             index  = progress.module_count++;
    ProgressModule* module = &progress.modules[index];
    module->key            = key;
    module->parent         = U32_MAX;
    module->finished       = time_now();
    progress_copy(module->path, sizeof(module->path), path);
    return index;
}

internal cstr progress_colour(ProgressStage stage)
{
    return stage == PROGRESS_CHECK   ? "\033[35m"
           : stage == PROGRESS_HIR   ? "\033[33m"
           : stage == PROGRESS_LLVM  ? "\033[34m"
           : stage == PROGRESS_OTHER ? "\033[33m"
                                     : "\033[36m";
}

internal void progress_line(char* line, u32 width, cstr colour)
{
    usize bytes = strlen(line), offset = 0, cells = 0;
    while (offset < bytes) {
        usize consumed;
        usize size = unicode_utf8_char_cell_width(
            (string){(u8*)line + offset, bytes - offset}, &consumed);
        if (cells + size >= width) {
            break;
        }
        offset += consumed;
        cells += size;
    }
    line[offset] = 0;
    progress_write("\r\033[2K");
    if (progress.colour) {
        progress_write(colour);
    }
    progress_write(line);
    if (progress.colour) {
        progress_write("\033[0m");
    }
    progress_write("\n");
}

internal cstr progress_name(cstr path)
{
    cstr name     = path;
    cstr previous = path;
    for (cstr p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            previous = name;
            name     = p + 1;
        }
    }
    return strcmp(name, "mod.n") == 0 ? previous : name;
}

// Traverse the first-import tree, retaining only selected rows. Omitted
// ancestors are explicitly marked with an ellipsis in the resulting view.
internal void progress_tree_order(u32         parent,
                                  u32         depth,
                                  bool        gap,
                                  const bool* selected,
                                  u32*        order,
                                  u32*        depths,
                                  bool*       gaps,
                                  u32*        count)
{
    for (u32 i = 0; i < progress.module_count; ++i) {
        if (progress.modules[i].parent != parent) {
            continue;
        }
        if (selected[i]) {
            order[*count]    = i;
            depths[*count]   = depth;
            gaps[(*count)++] = gap;
        }
        progress_tree_order(i,
                            depth + selected[i],
                            !selected[i],
                            selected,
                            order,
                            depths,
                            gaps,
                            count);
    }
}

internal bool
progress_later_sibling(u32 row, u32 depth, u32 count, const u32* depths)
{
    for (u32 i = row + 1; i < count; ++i) {
        if (depths[i] < depth) {
            return false;
        }
        if (depths[i] == depth) {
            return true;
        }
    }
    return false;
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
    cstr  frames[]   = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
    cstr  spinner    = frames[(milliseconds / 100) % 10];
    bool  lanes[PROGRESS_TASKS] = {0};
    usize active                = 0;
    u32   tool                  = U32_MAX;
    for (u32 i = 0; i < PROGRESS_TASKS; ++i) {
        if (progress.tasks[i].active) {
            lanes[progress.tasks[i].lane] = true;
            if (progress.tasks[i].stage == PROGRESS_OTHER) {
                tool = i;
            }
        }
    }
    for (u32 i = 0; i < PROGRESS_TASKS; ++i) {
        active += lanes[i];
    }
    char line[2048];
    snprintf(line,
             sizeof(line),
             " [o-o] nerd  %s  %.1fs  │  workers %zu/%u",
             spinner,
             milliseconds / 1000.0,
             active,
             progress.jobs);
    progress_line(line, width, "\033[1;36m");
    snprintf(line,
             sizeof(line),
             " ✓ parse %zu  check %zu  HIR %zu  LLVM %zu",
             progress.completed[PROGRESS_PARSE],
             progress.completed[PROGRESS_CHECK],
             progress.completed[PROGRESS_HIR],
             progress.completed[PROGRESS_LLVM]);
    progress_line(line, width, "\033[32m");

    u32  budget                     = progress.rows - 3 - (tool != U32_MAX);
    bool selected[PROGRESS_MODULES] = {0};
    u32  chosen                     = 0;
    if (progress.module_count) {
        selected[0] = true;
        ++chosen;
    }
    // Rotate crowded active sets so no worker is permanently hidden.
    u32 active_modules[PROGRESS_MODULES], active_count = 0;
    for (u32 i = 0; i < progress.module_count; ++i) {
        if (progress.modules[i].task) {
            active_modules[active_count++] = i;
        }
    }
    u32 pivot = active_count ? (u32)(milliseconds / 2000) % active_count : 0;
    for (u32 n = 0; n < active_count && chosen < budget; ++n) {
        u32 i = active_modules[(pivot + n) % active_count];
        if (!selected[i]) {
            selected[i] = true;
            ++chosen;
        }
    }
    for (u32 i = 0; i < progress.module_count && chosen < budget; ++i) {
        if (!selected[i]) {
            continue;
        }
        for (u32 parent = progress.modules[i].parent;
             parent != U32_MAX && chosen < budget;
             parent = progress.modules[parent].parent) {
            if (!selected[parent]) {
                selected[parent] = true;
                ++chosen;
            }
        }
    }
    while (chosen < budget) {
        u32 recent = U32_MAX;
        for (u32 i = 0; i < progress.module_count; ++i) {
            if (!selected[i] &&
                (recent == U32_MAX || progress.modules[i].finished >
                                          progress.modules[recent].finished)) {
                recent = i;
            }
        }
        if (recent == U32_MAX) {
            break;
        }
        selected[recent] = true;
        ++chosen;
    }
    u32  order[PROGRESS_ROWS], depths[PROGRESS_ROWS], count = 0;
    bool gaps[PROGRESS_ROWS];
    progress_tree_order(
        U32_MAX, 0, false, selected, order, depths, gaps, &count);
    for (u32 row = 0; row < budget; ++row) {
        cstr colour = "\033[2m";
        line[0]     = 0;
        if (row < count) {
            ProgressModule* module      = &progress.modules[order[row]];
            char            prefix[128] = " ";
            for (u32 d = 1; d < depths[row]; ++d) {
                strcat(prefix,
                       progress_later_sibling(row, d, count, depths) ? "│  "
                                                                     : "   ");
            }
            if (depths[row]) {
                strcat(prefix,
                       progress_later_sibling(row, depths[row], count, depths)
                           ? "├─ "
                           : "└─ ");
            }
            if (gaps[row]) {
                strcat(prefix, "⋯ ");
            }
            cstr name = progress_name(module->path);
            if (module->task) {
                ProgressTask* task = &progress.tasks[module->task - 1];
                snprintf(line,
                         sizeof(line),
                         "%s%s %s  %s · W%u · %.1fs%s%s",
                         prefix,
                         spinner,
                         name,
                         task->action,
                         task->lane + 1,
                         time_secs(time_elapsed(task->started, now)),
                         task->detail[0] ? " · " : "",
                         task->detail);
                colour = progress_colour(task->stage);
            } else {
                cstr states[] = {"scanned",
                                 "parsed",
                                 "checked",
                                 "HIR ready",
                                 "LLVM ready",
                                 "done"};
                snprintf(line,
                         sizeof(line),
                         "%s%s %s  %s",
                         prefix,
                         !module->seen     ? "○"
                         : module->success ? "✓"
                                           : "×",
                         name,
                         !module->seen     ? "queued"
                         : module->success ? states[module->stage]
                                           : "failed");
                if (module->seen) {
                    colour = module->success ? "\033[32m" : "\033[31m";
                }
            }
        }
        progress_line(line, width, colour);
    }
    if (tool != U32_MAX) {
        ProgressTask* task = &progress.tasks[tool];
        snprintf(line,
                 sizeof(line),
                 " %s %s  %.1fs · serial tool",
                 spinner,
                 task->action,
                 time_secs(time_elapsed(task->started, now)));
        progress_line(line, width, "\033[33m");
    }
    usize total    = progress.totals[progress.stage],
          done     = progress.completed[progress.stage];
    char  bar[128] = "";
    for (usize i = 0; i < 20; ++i) {
        bool fill = total ? i < (done > total ? total : done) * 20 / total
                          : i == (milliseconds / 100) % 20;
        strcat(bar, fill ? "█" : "░");
    }
    char status[128];
    if (total) {
        snprintf(status,
                 sizeof(status),
                 "%zu/%zu %s",
                 done,
                 total,
                 progress.stage == PROGRESS_HIR ? "HIR" : "LLVM");
    } else {
        snprintf(status,
                 sizeof(status),
                 "%s",
                 tool != U32_MAX ? "working" : "modules");
    }
    snprintf(line,
             sizeof(line),
             " %s  %s · %u%s modules hidden",
             bar,
             status,
             progress.module_count - chosen,
             progress.modules_omitted ? "+" : "");
    progress_line(line, width, "\033[36m");
    snprintf(line, sizeof(line), "\r\033[%uA", progress.rows);
    progress_write(line);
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

void build_progress_begin(bool enabled, u32 jobs)
{
    cstr setting = getenv("NERD_PROGRESS");
    cstr term    = getenv("TERM");
    if (!enabled || progress.running ||
        (setting && strcmp(setting, "0") == 0) || getenv("CI") ||
        getenv("NERD_PROFILE") || getenv("NERD_MEMORY_PROFILE") ||
        (term && strcmp(term, "dumb") == 0)) {
        return;
    }
    progress         = (typeof(progress)){0};
    progress.jobs    = jobs ? jobs : 1;
    progress_current = 0;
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
            ProgressTask* task         = &progress.tasks[i];
            task->active               = true;
            task->detail[0]            = 0;
            task->previous             = progress_current;
            bool lanes[PROGRESS_TASKS] = {0};
            for (u32 j = 0; j < PROGRESS_TASKS; ++j) {
                if (j != i && progress.tasks[j].active) {
                    lanes[progress.tasks[j].lane] = true;
                }
            }
            task->lane =
                task->previous ? progress.tasks[task->previous - 1].lane : 0;
            while (!task->previous && task->lane + 1 < PROGRESS_TASKS &&
                   lanes[task->lane]) {
                ++task->lane;
            }
            task->module =
                stage == PROGRESS_OTHER ? U32_MAX : progress_module(path);
            if (task->module != U32_MAX) {
                progress.modules[task->module].task = i + 1;
            }
            progress_current = i + 1;
            task->stage      = stage;
            task->started    = time_now();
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
    task->active     = false;
    progress_current = task->previous;
    if (task->module != U32_MAX) {
        ProgressModule* module = &progress.modules[task->module];
        module->task           = 0;
        module->finished       = time_now();
        module->stage          = task->stage;
        module->seen           = true;
        module->success        = success;
        for (u32 i = 0; i < PROGRESS_TASKS; ++i) {
            if (progress.tasks[i].active &&
                progress.tasks[i].module == task->module) {
                module->task = i + 1;
            }
        }
    }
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

void build_progress_dependency(string importer, string imported)
{
    if (!progress.running) {
        return;
    }
    mutex_lock(&g_output_mutex);
    u32 parent = progress_module(importer), child = progress_module(imported);
    if (parent != U32_MAX && child != U32_MAX && child != 0 &&
        parent != child && progress.modules[child].parent == U32_MAX) {
        bool cycle = false;
        for (u32 i = parent; i != U32_MAX; i = progress.modules[i].parent) {
            if (i == child) {
                cycle = true;
                break;
            }
        }
        if (!cycle) {
            progress.modules[child].parent = parent;
        }
    }
    mutex_unlock(&g_output_mutex);
}

void build_progress_detail(string detail)
{
    if (!progress.running || !progress_current) {
        return;
    }
    mutex_lock(&g_output_mutex);
    ProgressTask* task = &progress.tasks[progress_current - 1];
    progress_copy(task->detail, sizeof(task->detail), detail);
    mutex_unlock(&g_output_mutex);
}
