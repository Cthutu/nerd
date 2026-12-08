// Transient CLI progress. Begin/end belong to the command coordinator; all
// compiler workers must be joined before end. Events copy their labels.
#pragma once

#include <core/core.h>

typedef enum {
    PROGRESS_SCAN,
    PROGRESS_PARSE,
    PROGRESS_CHECK,
    PROGRESS_HIR,
    PROGRESS_LLVM,
    PROGRESS_OTHER,
    PROGRESS_STAGE_COUNT,
} ProgressStage;

void build_progress_begin(bool enabled, u32 jobs);
void build_progress_end(void);
// Retain the first import edge for a module (shared imports form a DAG).
void build_progress_dependency(string importer, string imported);
void build_progress_detail(string detail);
u32  build_progress_task(ProgressStage stage, cstr action, string path);
void build_progress_complete(u32 token, bool success);
void build_progress_total(ProgressStage stage, usize total);
