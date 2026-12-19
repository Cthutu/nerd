//------------------------------------------------------------------------------
// Whole-program front-end loading
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#include <compiler/build/front/front.h>
#include <compiler/build/progress.h>
#include <compiler/build/schedule.h>
#include <compiler/error/error.h>
#include <compiler/internal.h>
#include <compiler/modules/modules.h>

//------------------------------------------------------------------------------

internal string program_copy_string(Arena* arena, string value)
{
    u8* copy = (u8*)arena_alloc(arena, value.count);
    memcpy(copy, value.data, value.count);
    return (string){.data = copy, .count = value.count};
}

internal cstr program_copy_cstr(Arena* arena, cstr value)
{
    usize len  = strlen(value);
    char* copy = (char*)arena_alloc(arena, len + 1);
    memcpy(copy, value, len + 1);
    return copy;
}

internal cstr program_copy_cstr_from_string(Arena* arena, string value)
{
    char* copy = (char*)arena_alloc(arena, value.count + 1);
    memcpy(copy, value.data, value.count);
    copy[value.count] = '\0';
    return copy;
}

internal void program_append_source_fragment(StringBuilder* sb,
                                             Array(NerdSourceFragment) *
                                                 fragments,
                                             string source,
                                             string source_path)
{
    usize start = sb->size;
    sb_append_string(sb, source);
    if (source.count == 0 || source.data[source.count - 1] != '\n') {
        sb_append_char(sb, '\n');
    }
    usize end = sb->size;
    array_push(*fragments,
               (NerdSourceFragment){
                   .start        = start,
                   .end          = end,
                   .source_start = 0,
                   .source_path  = source_path,
               });
}

internal void program_rebind_sema_programs(ProgramInfo* program)
{
    for (u32 i = 0; i < array_count(program->modules); ++i) {
        program->modules[i].front_end.sema.program = program;
    }
}

// Workers capture phase records; only the coordinator publishes them.
typedef struct {
    cstr              phase;
    string            module;
    string            dependency;
    TimingProbeResult probe;
    TimeDuration      duration;
    bool              success;
    bool              policy;
    u32               ceiling, jobs;
    u64               grain;
    CompilerTaskWork  work;
} ProgramPhaseResult;

typedef struct {
    Array(ProgramPhaseResult) phases;
    ErrorContext diagnostics;
    bool         success;
} ProgramTaskResult;

internal thread_local ProgramTaskResult* program_task_result;

internal void program_task_policy(
    cstr phase, u32 ceiling, u32 jobs, CompilerTaskWork work, u64 grain)
{
    const char* profile = getenv("NERD_PROFILE");
    if (profile == NULL || strcmp(profile, "1") != 0) {
        return;
    }
    if (program_task_result != NULL) {
        array_push(program_task_result->phases,
                   ((ProgramPhaseResult){.phase   = phase,
                                         .policy  = true,
                                         .ceiling = ceiling,
                                         .jobs    = jobs,
                                         .grain   = grain,
                                         .work    = work}));
    } else {
        compiler_task_policy_emit(phase, ceiling, jobs, work, grain);
    }
}

internal void program_task_publish(ProgramTaskResult* result, Timing* timing)
{
    error_context_replay(&result->diagnostics);
    error_context_done(&result->diagnostics);
    for (usize i = 0; i < array_count(result->phases); ++i) {
        ProgramPhaseResult* phase = &result->phases[i];
        if (program_task_result != NULL) {
            array_push(program_task_result->phases, *phase);
            continue;
        }
        if (phase->policy) {
            compiler_task_policy_emit(phase->phase,
                                      phase->ceiling,
                                      phase->jobs,
                                      phase->work,
                                      phase->grain);
            continue;
        }
        if (phase->dependency.data != NULL) {
            timing_probe_dependency(phase->module, phase->dependency);
            continue;
        }
        timing_probe_emit(phase->probe,
                          COMPILER_STAGE_FRONT_END,
                          phase->phase,
                          phase->module,
                          phase->success,
                          0);
        if (timing != NULL) {
            timing_add(timing,
                       COMPILER_STAGE_FRONT_END,
                       phase->phase,
                       phase->duration);
        }
    }
    array_free(result->phases);
}

internal bool program_run_timed(
    Timing* timing, cstr phase, string module, bool (*run)(void*), void* data)
{
    ProgressStage stage =
        strcmp(phase, COMPILER_PHASE_LEX) == 0     ? PROGRESS_SCAN
        : strcmp(phase, COMPILER_PHASE_PARSE) == 0 ? PROGRESS_PARSE
        : strcmp(phase, COMPILER_PHASE_SEMA) == 0  ? PROGRESS_CHECK
                                                   : PROGRESS_HIR;
    cstr action         = stage == PROGRESS_SCAN    ? "scan"
                          : stage == PROGRESS_PARSE ? "parse"
                          : stage == PROGRESS_CHECK ? "check"
                                                    : "lower HIR";
    u32  progress_token = build_progress_task(stage, action, module);
    if (program_task_result != NULL) {
        TimingProbe     probe = timing_probe_begin();
        ThreadTimePoint start = thread_time_now();
        bool            ok    = run(data);
        build_progress_complete(progress_token, ok);
        ThreadTimePoint end = thread_time_now();
        array_push(program_task_result->phases,
                   ((ProgramPhaseResult){
                       .phase    = phase,
                       .module   = module,
                       .probe    = timing_probe_finish(probe),
                       .duration = thread_time_elapsed(start, end),
                       .success  = ok,
                   }));
        return ok;
    }
    TimingProbe probe         = timing_probe_begin();
    MemoryStats memory_before = compiler_memory_profile_begin();
    if (timing == NULL) {
        bool result = run(data);
        build_progress_complete(progress_token, result);
        timing_probe_end(
            probe, COMPILER_STAGE_FRONT_END, phase, module, result, 0);
        compiler_memory_profile_end(
            COMPILER_STAGE_FRONT_END, phase, memory_before);
        return result;
    }

    ThreadTimePoint start  = thread_time_now();
    bool            result = run(data);
    build_progress_complete(progress_token, result);
    ThreadTimePoint end = thread_time_now();
    timing_probe_end(probe, COMPILER_STAGE_FRONT_END, phase, module, result, 0);
    timing_add(timing,
               COMPILER_STAGE_FRONT_END,
               phase,
               thread_time_elapsed(start, end));
    compiler_memory_profile_end(COMPILER_STAGE_FRONT_END, phase, memory_before);
    return result;
}

typedef struct {
    NerdSource      source;
    FrontEndOptions options;
    FrontEndState*  front_end;
} ProgramFrontEndContext;

internal void program_select_local_on_blocks(const FrontEndOptions* options,
                                             const Lexer*           lexer,
                                             Ast*                   ast);

internal bool program_front_end_lex(void* data)
{
    ProgramFrontEndContext* ctx = data;
    if (!lex(ctx->source, &ctx->front_end->lexer)) {
        return false;
    }
    ctx->front_end->readiness.lexer = FRONT_END_PRODUCT_Complete;
    return true;
}

internal bool program_front_end_parse(void* data)
{
    ProgramFrontEndContext* ctx = data;
    ctx->front_end->ast         = ast_parse(&ctx->front_end->lexer);

    if (array_count(ctx->front_end->lexer.tokens) > 0 &&
        array_count(ctx->front_end->ast.nodes) == 0) {
        ctx->front_end->readiness.ast = FRONT_END_PRODUCT_Missing;
        return false;
    }
    front_end_collect_build_settings(ctx->front_end, &ctx->options);
    ctx->options.keywords = ctx->front_end->keywords;
    program_select_local_on_blocks(
        &ctx->options, &ctx->front_end->lexer, &ctx->front_end->ast);
    ctx->front_end->readiness.ast = FRONT_END_PRODUCT_Complete;
    return true;
}

internal bool program_front_end_sema(void* data)
{
    ProgramFrontEndContext* ctx = data;
    if (!sema_analyse(&ctx->front_end->lexer,
                      &ctx->front_end->ast,
                      &ctx->options,
                      &ctx->front_end->sema)) {
        ctx->front_end->readiness.sema = FRONT_END_PRODUCT_Missing;
        return false;
    }
    ctx->front_end->readiness.sema = FRONT_END_PRODUCT_Complete;
    ctx->front_end->readiness.semantic.declarations =
        FRONT_END_PRODUCT_Complete;
    ctx->front_end->readiness.semantic.bindings   = FRONT_END_PRODUCT_Complete;
    ctx->front_end->readiness.semantic.type_facts = FRONT_END_PRODUCT_Complete;
    return true;
}

internal bool program_front_end_hir(void* data)
{
    ProgramFrontEndContext* ctx = data;
    ctx->front_end->hir         = hir_generate(
        &ctx->front_end->lexer, &ctx->front_end->ast, &ctx->front_end->sema);
    ctx->front_end->readiness.hir = FRONT_END_PRODUCT_Complete;
    return true;
}

internal bool program_front_end_parse_only(NerdSource             source,
                                           const FrontEndOptions* options,
                                           Timing*                timing,
                                           FrontEndState*         front_end)
{
    ProgramFrontEndContext ctx = {
        .source    = source,
        .options   = options ? *options : (FrontEndOptions){0},
        .front_end = front_end,
    };

    bool result = program_run_timed(timing,
                                    COMPILER_PHASE_LEX,
                                    ctx.source.source_path,
                                    program_front_end_lex,
                                    &ctx);
    if (result && ctx.options.verbose) {
        lex_dump(&ctx.front_end->lexer);
    }

    if (result) {
        result = program_run_timed(timing,
                                   COMPILER_PHASE_PARSE,
                                   ctx.source.source_path,
                                   program_front_end_parse,
                                   &ctx);
        if (result && ctx.options.verbose) {
            ast_dump(&ctx.front_end->ast, &ctx.front_end->lexer);
        }
    }

    return result;
}

internal bool program_front_end_finish(ProgramInfo*           program,
                                       u32                    module_index,
                                       const FrontEndOptions* options,
                                       Timing*                timing,
                                       bool require_entry_point)
{
    ModuleInfo*     module         = &program->modules[module_index];
    FrontEndOptions module_options = options ? *options : (FrontEndOptions){0};
    module_options.keywords        = module->front_end.keywords;
    module_options.program         = program;
    module_options.current_module_index = module_index;
    module_options.require_entry_point  = require_entry_point;

    ProgramFrontEndContext ctx          = {
        .source =
            {
                .source      = module->front_end.lexer.source.source,
                .source_path = module->front_end.lexer.source.source_path,
            },
        .options   = module_options,
        .front_end = &module->front_end,
    };

    bool result = program_run_timed(timing,
                                    COMPILER_PHASE_SEMA,
                                    ctx.source.source_path,
                                    program_front_end_sema,
                                    &ctx);
    return result;
}

typedef struct {
    ProgramInfo*           program;
    const FrontEndOptions* options;
    ProgramTaskResult*     results;
} ProgramHirTasks;

internal bool program_hir_task(void* data, usize index)
{
    ProgramHirTasks*   tasks  = data;
    ModuleInfo*        module = &tasks->program->modules[index];
    ProgramTaskResult* result = &tasks->results[index];
    error_context_init(&result->diagnostics, ERROR_RENDER_NORMAL, true);
    ErrorContext*      previous = error_context_select(&result->diagnostics);
    ProgramTaskResult* previous_task = program_task_result;
    program_task_result              = result;
    ProgramFrontEndContext ctx       = {
        .source    = module->front_end.lexer.source,
        .options   = *tasks->options,
        .front_end = &module->front_end,
    };
    result->success     = program_run_timed(NULL,
                                            COMPILER_PHASE_HIR_GEN,
                                            ctx.source.source_path,
                                            program_front_end_hir,
                                            &ctx);
    program_task_result = previous_task;
    error_context_select(previous);
    return result->success;
}

internal bool program_front_end_generate_hir(ProgramInfo*           program,
                                             const FrontEndOptions* options,
                                             Timing*                timing)
{
    FrontEndOptions effective_options =
        options ? *options : (FrontEndOptions){0};
    // Preserve the public import graph and loader identities. Semantic
    // scheduling also claims implicit core, without adding artifact imports.
    for (u32 i = 0; i < array_count(program->modules); ++i) {
        const ModuleInfo* module = &program->modules[i];
        for (u32 j = 0; j < array_count(module->imported_module_indices); ++j) {
            string dependency =
                s(program->modules[module->imported_module_indices[j]]
                      .resolved_path);
            if (program_task_result != NULL) {
                array_push(program_task_result->phases,
                           ((ProgramPhaseResult){
                               .module     = s(module->resolved_path),
                               .dependency = dependency,
                           }));
            } else {
                timing_probe_dependency(s(module->resolved_path), dependency);
            }
        }
    }
    if (effective_options.skip_hir_generation) {
        return true;
    }
    build_progress_total(PROGRESS_HIR, array_count(program->modules));

    for (u32 i = 0; i < array_count(program->modules); ++i) {
        lex_prepare_line_indexes(&program->line_indexes,
                                 program->modules[i].front_end.lexer.source);
    }

    if (effective_options.auto_jobs) {
        CompilerTaskWork work = {0};
        for (usize i = 0; i < array_count(program->modules); ++i) {
            compiler_task_work_add(
                &work, array_count(program->modules[i].front_end.ast.nodes));
        }
        effective_options.jobs = compiler_task_jobs(
            effective_options.jobs, work, COMPILER_HIR_GRAIN);
        program_task_policy("HIR",
                            options->jobs,
                            effective_options.jobs,
                            work,
                            COMPILER_HIR_GRAIN);
    }

    if (effective_options.jobs > 1 && !effective_options.verbose &&
        getenv("NERD_MEMORY_PROFILE") == NULL) {
        usize count                      = array_count(program->modules);
        Array(ProgramTaskResult) results = NULL;
        array_requires_size(results, count);
        memset(results, 0, count * sizeof(*results));
        ProgramHirTasks tasks = {program, &effective_options, results};
        TaskRunStatus   status =
            task_run(count, effective_options.jobs, program_hir_task, &tasks);
        for (usize i = 0; i < count; ++i) {
            program_task_publish(&results[i], timing);
        }
        array_free(results);
        if (status == TASK_RUN_START_FAILED) {
            return error_runtime("Failed to start front-end workers");
        }
        return status == TASK_RUN_OK;
    }

    for (u32 i = 0; i < array_count(program->modules); ++i) {
        ModuleInfo*            module = &program->modules[i];
        ProgramFrontEndContext ctx    = {
            .source =
                {
                    .source      = module->front_end.lexer.source.source,
                    .source_path = module->front_end.lexer.source.source_path,
                },
            .options   = effective_options,
            .front_end = &module->front_end,
        };
        if (!program_run_timed(timing,
                               COMPILER_PHASE_HIR_GEN,
                               ctx.source.source_path,
                               program_front_end_hir,
                               &ctx)) {
            return false;
        }
        if (effective_options.verbose) {
            hir_dump(&module->front_end.hir,
                     &module->front_end.lexer,
                     &module->front_end.sema);
        }
    }

    return true;
}

internal bool program_keyword_is_defined(const FrontEndOptions* options,
                                         string                 name)
{
    if (!options->release && string_eq_cstr(name, "debug")) {
        return true;
    }
    if (options->release && string_eq_cstr(name, "release")) {
        return true;
    }
#if OS_WINDOWS
    if (string_eq_cstr(name, "windows")) {
        return true;
    }
#endif
#if OS_LINUX
    if (string_eq_cstr(name, "linux")) {
        return true;
    }
#endif
#if OS_MACOS
    if (string_eq_cstr(name, "macos")) {
        return true;
    }
#endif
#if OS_BSD
    if (string_eq_cstr(name, "bsd")) {
        return true;
    }
#endif
#if OS_POSIX
    if (string_eq_cstr(name, "posix")) {
        return true;
    }
#endif
#if ARCH_X86_64
    if (string_eq_cstr(name, "x64")) {
        return true;
    }
#endif

    for (u32 i = 0; i < array_count(options->keywords); ++i) {
        if (string_eq(name, options->keywords[i])) {
            return true;
        }
    }
    return false;
}

internal bool program_top_on_is_enabled(const FrontEndOptions* options,
                                        const Lexer*           lexer,
                                        const Ast*             ast,
                                        const AstNode*         node)
{
    ASSERT(node->kind == AK_TopOn, "Expected top-level on node");
    const AstTopOnInfo* info = &ast->top_ons[node->a];
    bool                enabled =
        program_keyword_is_defined(options, lexer->strings[info->string_index]);
    return info->is_negated ? !enabled : enabled;
}

// Keep conditional source structure in the parsed AST for tooling, then expose
// only the selected local body to semantic analysis and lowering.
internal void program_select_local_on_blocks(const FrontEndOptions* options,
                                             const Lexer*           lexer,
                                             Ast*                   ast)
{
    for (u32 i = 0; i < array_count(ast->nodes); ++i) {
        AstNode* node = &ast->nodes[i];
        if (node->kind != AK_TopOn || !ast->top_ons[node->a].is_statement) {
            continue;
        }

        const AstTopOnInfo* info = &ast->top_ons[node->a];
        AstNode*            body = &ast->nodes[info->body_node_index];
        ASSERT(body->kind == AK_Block, "Expected local on body block");
        bool enabled    = program_top_on_is_enabled(options, lexer, ast, node);
        u32  body_first = body->a;
        u32  body_end   = body->b;
        if (!enabled) {
            for (u32 child = body_first; child < body_end; ++child) {
                ast->nodes[child].flags |= ANF_Disabled;
            }
            body->a = body_end;
            body->b = body_end;
        }

        node->kind = AK_Block;
        node->a    = info->body_node_index;
        node->b    = body_end;
    }
}

internal ErrorSpan program_node_span(const Lexer* lexer, const AstNode* node)
{
    const Token* token = &lexer->tokens[node->token_index];
    return (ErrorSpan){.start = token->offset,
                       .end   = lex_token_end_offset(lexer, token)};
}

internal bool program_validate_top_on_assertion(const FrontEndOptions* options,
                                                const Lexer*           lexer,
                                                const Ast*             ast,
                                                const AstNode*         node)
{
    ASSERT(node->kind == AK_TopOn, "Expected top-level on node");
    const AstTopOnInfo* info = &ast->top_ons[node->a];
    if (!info->is_assert ||
        program_top_on_is_enabled(options, lexer, ast, node)) {
        return true;
    }
    return error_0336_platform_assertion_failed(
        lexer->source,
        program_node_span(lexer, node),
        lexer->strings[info->string_index],
        info->is_negated);
}

internal void program_collect_build_entries(FrontEndState*   state,
                                            FrontEndOptions* options,
                                            u32              first,
                                            u32              end)
{
    const Lexer* lexer = &state->lexer;
    const Ast*   ast   = &state->ast;
    for (u32 i = first; i < end; ++i) {
        const AstNode* node = &ast->nodes[i];
        if (node->kind == AK_TopOn) {
            const AstTopOnInfo* info = &ast->top_ons[node->a];
            if (info->is_assert || info->is_statement) {
                continue;
            }
            const AstNode* body = &ast->nodes[info->body_node_index];
            if (program_top_on_is_enabled(options, lexer, ast, node)) {
                program_collect_build_entries(state, options, body->a, body->b);
            }
            i = body->b - 1;
            continue;
        }
        if (node->kind != AK_Pragma) {
            continue;
        }
        const AstPragmaInfo* entry = &ast->pragmas[node->a];
        string               key   = lex_symbol(lexer, entry->symbol_handle);
        if (!entry->build_entry) {
            if (!entry->param_count && string_eq_cstr(key, "windowed")) {
                state->windowed_defined = true;
                state->windowed         = true;
            }
            continue;
        }
        if (!entry->param_count) {
            continue;
        }
        const AstPragmaParam* value = &ast->pragma_params[entry->first_param];
        if (string_eq_cstr(key, "define")) {
            string name = lexer->strings[value->value_index];
            if (!program_keyword_is_defined(options, name)) {
                array_push(state->keywords, name);
            }
            options->keywords = state->keywords;
        } else if (string_eq_cstr(key, "windowed")) {
            state->windowed_defined = true;
            state->windowed         = value->bool_value;
        } else if (string_eq_cstr(key, "library_path")) {
            string source_path = lexer->source.source_path;
            usize  offset      = lexer->tokens[node->token_index].offset;
            for (usize j = 0; j < array_count(lexer->source.fragments); ++j) {
                const NerdSourceFragment* fragment =
                    &lexer->source.fragments[j];
                if (offset >= fragment->start && offset < fragment->end) {
                    source_path = fragment->source_path;
                    break;
                }
            }
            array_push(
                state->library_paths,
                ((BuildLibraryPath){.value = lexer->strings[value->value_index],
                                    .source_path = source_path,
                                    .environment = entry->environment_path}));
        }
    }
}

void front_end_collect_build_settings(FrontEndState*         state,
                                      const FrontEndOptions* options)
{
    FrontEndOptions local = options ? *options : (FrontEndOptions){0};
    for (usize i = 0; i < array_count(local.keywords); ++i) {
        array_push(state->keywords, local.keywords[i]);
    }
    local.keywords = state->keywords;
    program_collect_build_entries(
        state, &local, 0, (u32)array_count(state->ast.nodes));
}

// Stable topological order keeps importers ahead of shared dependencies too.
internal bool program_compose_build_settings(ProgramInfo* program)
{
    usize count         = array_count(program->modules);
    Array(u32) incoming = NULL;
    Array(bool) emitted = NULL;
    Array(u32) order    = NULL;
    Array(u8) windowed  = NULL;
    for (usize i = 0; i < count; ++i) {
        array_push(incoming, 0);
        array_push(emitted, false);
        array_push(windowed, 0);
    }
    for (usize i = 0; i < count; ++i) {
        const ModuleInfo* module = &program->modules[i];
        for (usize j = 0; j < array_count(module->imported_module_indices);
             ++j) {
            ++incoming[module->imported_module_indices[j]];
        }
    }
    for (usize step = 0; step < count; ++step) {
        u32 selected = U32_MAX;
        for (u32 i = 0; i < count; ++i) {
            if (!emitted[i] && !incoming[i]) {
                selected = i;
                break;
            }
        }
        if (selected == U32_MAX) {
            array_free(incoming);
            array_free(emitted);
            array_free(order);
            array_free(windowed);
            return error_runtime("Cyclic module build configuration");
        }
        emitted[selected] = true;
        array_push(order, selected);
        const ModuleInfo*    module = &program->modules[selected];
        const FrontEndState* state  = &module->front_end;
        for (usize j = 0; j < array_count(state->library_paths); ++j) {
            array_push(program->library_paths, state->library_paths[j]);
        }
        for (usize j = 0; j < array_count(module->imported_module_indices);
             ++j) {
            --incoming[module->imported_module_indices[j]];
        }
    }
    // 0 unset, 1 console, 2 windowed, 3 unresolved sibling conflict.
    for (usize i = count; i > 0; --i) {
        u32               index  = order[i - 1];
        const ModuleInfo* module = &program->modules[index];
        if (module->front_end.windowed_defined) {
            windowed[index] = module->front_end.windowed ? 2 : 1;
            continue;
        }
        for (usize j = 0; j < array_count(module->imported_module_indices);
             ++j) {
            u8 inherited = windowed[module->imported_module_indices[j]];
            if (!inherited) {
                continue;
            }
            if (windowed[index] && windowed[index] != inherited) {
                windowed[index] = 3;
            } else {
                windowed[index] = inherited;
            }
        }
    }
    u8 result         = windowed[program->root_module_index];
    program->windowed = result == 2;
    array_free(incoming);
    array_free(emitted);
    array_free(order);
    array_free(windowed);
    return result != 3 ||
           error_runtime(
               "Conflicting imported windowed settings; specify windowed: "
               "yes/no in the importing root's build block");
}

internal u32 program_find_module_by_path(const ProgramInfo* program,
                                         cstr               resolved_path)
{
    for (u32 i = 0; i < array_count(program->modules); ++i) {
        if (strcmp(program->modules[i].resolved_path, resolved_path) == 0) {
            return i;
        }
    }
    return U32_MAX;
}

internal bool program_source_is_folder_module(NerdSource source)
{
    Arena temp = {0};
    arena_init(&temp);
    cstr file_path = module_source_file_path(&temp, source);
    bool result    = false;
    if (file_path != NULL) {
        result = string_eq_cstr(path_filename(s(file_path)), "mod.n");
    }
    arena_done(&temp);
    return result;
}

internal bool program_path_is_module_part_file(cstr path)
{
    string filename = path_filename(s(path));
    if (string_eq_cstr(filename, "mod.n") ||
        !path_has_extension(filename, ".n")) {
        return false;
    }
    return true;
}

internal int program_compare_cstr_ptr(const void* lhs, const void* rhs)
{
    const cstr* a = lhs;
    const cstr* b = rhs;
    return strcmp(*a, *b);
}

internal Array(cstr)
    program_collect_implicit_part_paths(Arena* arena, cstr module_dir)
{
    Array(cstr) part_paths = NULL;
    DirIter iter           = {0};
    if (!dir_iter_init(&iter, module_dir)) {
        return NULL;
    }

    cstr path         = NULL;
    bool is_directory = false;
    while (dir_iter_next(&iter, arena, &path, &is_directory)) {
        if (is_directory || !program_path_is_module_part_file(path)) {
            continue;
        }
        array_push(part_paths, path);
    }
    dir_iter_done(&iter);

    if (array_count(part_paths) > 1) {
        qsort(part_paths,
              array_count(part_paths),
              sizeof(part_paths[0]),
              program_compare_cstr_ptr);
    }

    return part_paths;
}

internal bool program_path_matches_source(NerdSource source, cstr path)
{
    Arena temp = {0};
    arena_init(&temp);
    cstr source_path = module_source_file_path(&temp, source);
    bool result      = source_path != NULL && strcmp(source_path, path) == 0;
    arena_done(&temp);
    return result;
}

internal bool program_mod_ref_matches_path(const Lexer*         lexer,
                                           const Ast*           ast,
                                           const AstModulePath* module_path,
                                           cstr                 path)
{
    if (module_path->symbol_count == 0) {
        return false;
    }

    string module_name =
        lex_symbol(lexer,
                   ast->module_path_symbols[module_path->first_symbol +
                                            module_path->symbol_count - 1]);
    return string_eq(module_name, path_stem(s(path)));
}

internal bool program_mod_explicitly_uses_child_path(const Lexer* lexer,
                                                     const Ast*   ast,
                                                     cstr         path)
{
    for (u32 i = 0; i < array_count(ast->nodes); ++i) {
        const AstNode* node = &ast->nodes[i];
        if (node->kind != AK_ModRef) {
            continue;
        }
        if (program_mod_ref_matches_path(
                lexer, ast, &ast->module_paths[node->a], path)) {
            return true;
        }
    }
    return false;
}

internal bool
program_parse_module_header(NerdSource source, Lexer* out_lexer, Ast* out_ast)
{
    if (!lex(source, out_lexer)) {
        return false;
    }

    *out_ast = ast_parse(out_lexer);
    return array_count(out_ast->nodes) > 0 ||
           array_count(out_lexer->tokens) == 0;
}

internal bool program_expand_part_root(ProgramInfo* program,
                                       NerdSource   source,
                                       NerdSource*  out_source)
{
    Arena temp = {0};
    arena_init(&temp);

    cstr source_path = module_source_file_path(&temp, source);
    if (source_path == NULL || !program_path_is_module_part_file(source_path)) {
        arena_done(&temp);
        *out_source = source;
        return true;
    }

    cstr module_dir = path_dirname(&temp, source_path);
    cstr mod_path   = path_join(&temp, module_dir, "mod.n");
    if (!path_exists(mod_path) || path_is_directory(mod_path)) {
        arena_done(&temp);
        *out_source = source;
        return true;
    }

    FileMap mod_map    = {0};
    string  mod_source = filemap_load(mod_path, &mod_map);
    if (mod_source.data == NULL) {
        arena_done(&temp);
        *out_source = source;
        return true;
    }

    Lexer mod_lexer = {0};
    Ast   mod_ast   = {0};
    if (!program_parse_module_header(
            (NerdSource){.source = mod_source, .source_path = s(mod_path)},
            &mod_lexer,
            &mod_ast)) {
        ast_done(&mod_ast);
        lex_done(&mod_lexer);
        filemap_unload(&mod_map);
        arena_done(&temp);
        *out_source = source;
        return true;
    }
    if (program_mod_explicitly_uses_child_path(
            &mod_lexer, &mod_ast, source_path)) {
        ast_done(&mod_ast);
        lex_done(&mod_lexer);
        filemap_unload(&mod_map);
        arena_done(&temp);
        *out_source = source;
        return true;
    }

    Array(cstr) part_paths =
        program_collect_implicit_part_paths(&temp, module_dir);
    string mod_source_path = program_copy_string(&program->arena, s(mod_path));
    string root_source_path =
        program_copy_string(&program->arena, source.source_path);
    Array(string) part_source_paths = NULL;
    for (u32 i = 0; i < array_count(part_paths); ++i) {
        array_push(part_source_paths,
                   program_copy_string(&program->arena, s(part_paths[i])));
    }

    StringBuilder sb = {0};
    sb_init(&sb, &program->arena);
    Array(NerdSourceFragment) fragments = NULL;
    program_append_source_fragment(
        &sb, &fragments, mod_source, mod_source_path);

    for (u32 i = 0; i < array_count(part_paths); ++i) {
        if (program_mod_explicitly_uses_child_path(
                &mod_lexer, &mod_ast, part_paths[i])) {
            continue;
        }

        sb_append_char(&sb, '\n');
        if (program_path_matches_source(source, part_paths[i])) {
            program_append_source_fragment(
                &sb, &fragments, source.source, root_source_path);
            continue;
        }

        FileMap part_map    = {0};
        string  part_source = filemap_load(part_paths[i], &part_map);
        if (part_source.data == NULL) {
            continue;
        }
        program_append_source_fragment(
            &sb, &fragments, part_source, part_source_paths[i]);
        filemap_unload(&part_map);
    }

    string expanded = sb_to_string(&sb);
    for (u32 i = 0; i < array_count(fragments); ++i) {
        fragments[i].source =
            string_from(expanded.data + fragments[i].start,
                        fragments[i].end - fragments[i].start);
    }
    *out_source = (NerdSource){
        .source      = expanded,
        .source_path = source.source_path,
        .fragments   = fragments,
    };

    array_free(part_source_paths);
    array_free(part_paths);
    ast_done(&mod_ast);
    lex_done(&mod_lexer);
    filemap_unload(&mod_map);
    arena_done(&temp);
    return true;
}

internal bool program_expand_module_parts(ProgramInfo* program,
                                          NerdSource   source,
                                          const Lexer* lexer,
                                          const Ast*   ast,
                                          NerdSource*  out_source)
{
    if (!program_source_is_folder_module(source)) {
        *out_source = source;
        return true;
    }

    Arena temp = {0};
    arena_init(&temp);

    cstr source_path = module_source_file_path(&temp, source);
    if (source_path == NULL) {
        arena_done(&temp);
        *out_source = source;
        return true;
    }
    cstr module_dir = path_dirname(&temp, source_path);
    Array(cstr) part_paths =
        program_collect_implicit_part_paths(&temp, module_dir);

    if (array_count(part_paths) == 0) {
        array_free(part_paths);
        arena_done(&temp);
        *out_source = source;
        return true;
    }

    string root_source_path =
        program_copy_string(&program->arena, source.source_path);
    Array(string) part_source_paths = NULL;
    for (u32 i = 0; i < array_count(part_paths); ++i) {
        array_push(part_source_paths,
                   program_copy_string(&program->arena, s(part_paths[i])));
    }

    StringBuilder sb = {0};
    sb_init(&sb, &program->arena);
    Array(NerdSourceFragment) fragments = NULL;
    program_append_source_fragment(
        &sb, &fragments, source.source, root_source_path);

    for (u32 i = 0; i < array_count(part_paths); ++i) {
        if (program_mod_explicitly_uses_child_path(lexer, ast, part_paths[i])) {
            continue;
        }

        FileMap part_map    = {0};
        string  part_source = filemap_load(part_paths[i], &part_map);
        if (part_source.data == NULL) {
            cstr missing = program_copy_cstr(&program->arena, part_paths[i]);
            array_free(part_paths);
            arena_done(&temp);
            return error_runtime("Failed to load module part: %s", missing);
        }

        sb_append_char(&sb, '\n');
        program_append_source_fragment(
            &sb, &fragments, part_source, part_source_paths[i]);
        filemap_unload(&part_map);
    }

    string expanded = sb_to_string(&sb);
    for (u32 i = 0; i < array_count(fragments); ++i) {
        fragments[i].source =
            string_from(expanded.data + fragments[i].start,
                        fragments[i].end - fragments[i].start);
    }
    array_free(part_source_paths);
    array_free(part_paths);
    arena_done(&temp);

    *out_source = (NerdSource){
        .source      = expanded,
        .source_path = source.source_path,
        .fragments   = fragments,
    };
    return true;
}

internal bool program_front_end_parse_module(ProgramInfo*           program,
                                             NerdSource             source,
                                             const FrontEndOptions* options,
                                             Timing*                timing,
                                             FrontEndState*         front_end)
{
    if (!program_front_end_parse_only(source, options, timing, front_end)) {
        return false;
    }

    NerdSource expanded_source = {0};
    if (!program_expand_module_parts(program,
                                     source,
                                     &front_end->lexer,
                                     &front_end->ast,
                                     &expanded_source)) {
        return false;
    }

    if (expanded_source.source.data == source.source.data &&
        expanded_source.source.count == source.source.count) {
        return true;
    }

    front_end_results_done(front_end);
    return program_front_end_parse_only(
        expanded_source, options, timing, front_end);
}

// Parse siblings ahead of the depth-first loader, without assigning module IDs.
// A cache entry owns all source/AST storage until the loader adopts it.
typedef struct {
    ProgramInfo       storage;
    NerdSource        source;
    FrontEndState     front_end;
    FrontEndOptions   options;
    ProgramTaskResult result;
    bool              adopted;
} ProgramParseEntry;

typedef struct ProgramLoadState {
    Array(ProgramParseEntry*) parses;
    Array(u32) check_order;
    Array(usize) check_phase_slots;
} ProgramLoadState;

internal ProgramParseEntry* program_cached_parse(ProgramInfo* program,
                                                 cstr         path)
{
    if (program->load_state == NULL) {
        return NULL;
    }
    for (usize i = 0; i < array_count(program->load_state->parses); ++i) {
        ProgramParseEntry* entry = program->load_state->parses[i];
        if (string_eq_cstr(entry->source.source_path, path)) {
            return entry;
        }
    }
    return NULL;
}

internal bool program_parse_task(void* data, usize index)
{
    ProgramParseEntry* entry = ((ProgramParseEntry**)data)[index];
    error_context_init(&entry->result.diagnostics, ERROR_RENDER_NORMAL, true);
    ErrorContext* previous = error_context_select(&entry->result.diagnostics);
    ProgramTaskResult* previous_task = program_task_result;
    program_task_result              = &entry->result;
    entry->result.success = program_front_end_parse_module(&entry->storage,
                                                           entry->source,
                                                           &entry->options,
                                                           NULL,
                                                           &entry->front_end);
    program_task_result   = previous_task;
    error_context_select(previous);
    // Keep parsing independent siblings even if one fails. The DFS visit
    // determines which error is observable, not worker completion order.
    return true;
}

internal void program_prefetch_imports(ProgramInfo*           program,
                                       const FrontEndOptions* options,
                                       const Lexer*           lexer,
                                       const Ast*             ast,
                                       u32                    first_node,
                                       u32                    end_node,
                                       Array(ProgramParseEntry*) * pending)
{
    for (u32 i = first_node; i < end_node; ++i) {
        const AstNode* node = &ast->nodes[i];
        if (node->kind == AK_TopOn) {
            const AstTopOnInfo* info = &ast->top_ons[node->a];
            if (info->is_assert) {
                continue;
            }
            const AstNode* body = &ast->nodes[info->body_node_index];
            if (program_top_on_is_enabled(options, lexer, ast, node)) {
                program_prefetch_imports(
                    program, options, lexer, ast, body->a, body->b, pending);
            }
            i = body->b - 1;
            continue;
        }
        if (node->kind != AK_ModRef) {
            continue;
        }
        Arena temp = {0};
        arena_init(&temp);
        ModuleResolveResult resolved = {0};
        ModuleResolveStatus status =
            module_resolve_path(&temp,
                                program->root_source,
                                lexer,
                                ast,
                                &ast->module_paths[node->a],
                                &resolved);
        if (status == MRS_Found) {
            build_progress_dependency(lexer->source.source_path,
                                      s(resolved.resolved_path));
        }
        if (status == MRS_Found &&
            program_find_module_by_path(program, resolved.resolved_path) ==
                U32_MAX &&
            program_cached_parse(program, resolved.resolved_path) == NULL) {
            FileMap mapping = {0};
            string  source  = filemap_load(resolved.resolved_path, &mapping);
            if (source.data != NULL) {
                ProgramParseEntry* entry = ALLOC(sizeof(*entry));
                *entry = (ProgramParseEntry){.options = *options};
                arena_init(&entry->storage.arena);
                entry->source = (NerdSource){
                    .source =
                        program_copy_string(&entry->storage.arena, source),
                    .source_path = s(program_copy_cstr(&entry->storage.arena,
                                                       resolved.resolved_path)),
                };
                filemap_unload(&mapping);
                array_push(program->load_state->parses, entry);
                array_push(*pending, entry);
            }
        }
        arena_done(&temp);
    }
}

internal void program_load_state_done(ProgramInfo* program)
{
    if (program->load_state == NULL) {
        return;
    }
    for (usize i = 0; i < array_count(program->load_state->parses); ++i) {
        ProgramParseEntry* entry = program->load_state->parses[i];
        if (!entry->adopted) {
            array_free(entry->front_end.lexer.source.fragments);
            front_end_results_done(&entry->front_end);
            arena_done(&entry->storage.arena);
        }
        error_context_done(&entry->result.diagnostics);
        array_free(entry->result.phases);
        FREE(entry);
    }
    array_free(program->load_state->parses);
    array_free(program->load_state->check_order);
    array_free(program->load_state->check_phase_slots);
    FREE(program->load_state);
    program->load_state = NULL;
}

internal void program_collect_module_exports(ModuleInfo* module)
{
    const Ast*  ast  = &module->front_end.ast;
    const Sema* sema = &module->front_end.sema;

    for (u32 i = 0; i < array_count(sema->decls); ++i) {
        const SemaDecl* decl = &sema->decls[i];
        if (decl->bind_node_index == sema_no_decl()) {
            continue;
        }
        if (decl->bind_node_index >= array_count(ast->nodes)) {
            continue;
        }
        const AstNode* bind      = &ast->nodes[decl->bind_node_index];
        bool           is_public = ast_has_flag(bind, ANF_Public);
        for (u32 method = 0; !is_public && method < array_count(sema->methods);
             ++method) {
            is_public = sema->methods[method].decl_index == i &&
                        sema->methods[method].is_public;
        }
        if (!is_public) {
            continue;
        }
        array_push(module->export_decl_indices, i);
    }

    for (u32 i = 0; i < array_count(ast->nodes); ++i) {
        const AstNode* node = &ast->nodes[i];
        if (node->kind != AK_Use || !ast_has_flag(node, ANF_Public)) {
            continue;
        }
        if (node->a >= array_count(sema->node_type_indices)) {
            continue;
        }

        u32 module_type = sema->node_type_indices[node->a];
        if (module_type == sema_no_type() ||
            sema->types[module_type].kind != STK_Module) {
            continue;
        }

        const SemaType* use_module          = &sema->types[module_type];
        u32             import_module_index = use_module->return_type;
        if (module->front_end.sema.program == NULL ||
            import_module_index >=
                array_count(module->front_end.sema.program->modules)) {
            continue;
        }

        const ModuleInfo* import_module =
            &module->front_end.sema.program->modules[import_module_index];
        for (u32 j = 0; j < use_module->param_count; ++j) {
            u32 symbol =
                sema->type_param_symbols[use_module->first_param_type + j];
            u32 import_decl_index =
                j < array_count(import_module->export_decl_indices)
                    ? import_module->export_decl_indices[j]
                    : sema_no_decl();

            for (u32 decl_index = 0; decl_index < array_count(sema->decls);
                 ++decl_index) {
                const SemaDecl* decl = &sema->decls[decl_index];
                if (decl->symbol_handle == symbol &&
                    decl->bind_node_index == sema_no_decl() &&
                    decl->import_module_index == import_module_index &&
                    decl->import_decl_index == import_decl_index) {
                    array_push(module->export_decl_indices, decl_index);
                    break;
                }
            }
        }
    }
}

internal void program_defer_check(ProgramInfo* program, u32 index)
{
    program->modules[index].state = MODULE_Discovered;
    array_push(program->load_state->check_order, index);
    array_push(program->load_state->check_phase_slots,
               array_count(program_task_result->phases));
    array_push(program_task_result->phases, ((ProgramPhaseResult){0}));
}

// Imported generic checking can append semantic types, specializations and
// symbols in any transitive dependency. Claim the whole closure exclusively.
// Overlapping closures retain their original DFS checking order.
internal void
program_check_closure(ProgramInfo* program, u32 index, u32 core, bool* closure)
{
    if (closure[index]) {
        return;
    }
    closure[index]     = true;
    ModuleInfo* module = &program->modules[index];
    for (usize i = 0; i < array_count(module->imported_module_indices); ++i) {
        program_check_closure(
            program, module->imported_module_indices[i], core, closure);
    }
    if (core != U32_MAX && core != index) {
        program_check_closure(program, core, core, closure);
    }
}

typedef struct {
    ProgramInfo view;
    Array(bool) closure;
    u32               module_index;
    FrontEndOptions   options;
    ProgramTaskResult result;
} ProgramCheckTask;

internal bool program_check_task(void* data, usize index)
{
    ProgramCheckTask* task          = &((ProgramCheckTask*)data)[index];
    Arena             previous_temp = temp_arena;
    temp_arena                      = (Arena){0};
    arena_init(&temp_arena);
    error_context_init(&task->result.diagnostics, ERROR_RENDER_NORMAL, true);
    ErrorContext* previous = error_context_select(&task->result.diagnostics);
    ProgramTaskResult* previous_task = program_task_result;
    program_task_result              = &task->result;
    task->result.success             = program_front_end_finish(
        &task->view,
        task->module_index,
        &task->options,
        NULL,
        task->module_index == task->view.root_module_index &&
            task->options.require_entry_point);
    if (task->result.success) {
        ModuleInfo* module = &task->view.modules[task->module_index];
        program_collect_module_exports(module);
        module->state = MODULE_Loaded;
    }
    program_task_result = previous_task;
    error_context_select(previous);
    arena_done(&temp_arena);
    temp_arena = previous_temp;
    return true;
}

internal bool program_check_discovered(ProgramInfo*           program,
                                       const FrontEndOptions* options)
{
    ProgramLoadState* state = program->load_state;
    usize             count = array_count(program->modules);
    u32               core  = U32_MAX;
    for (u32 i = 0; i < count; ++i) {
        if (core == U32_MAX &&
            string_eq_cstr(program->modules[i].qualified_name, "core")) {
            core = i;
        }
    }
    usize next = 0;
    while (next < array_count(state->check_order)) {
        Array(ProgramCheckTask) tasks = NULL;
        Array(bool) claimed           = NULL;
        array_requires_size(claimed, count);
        memset(claimed, 0, count * sizeof(*claimed));
        while (next + array_count(tasks) < array_count(state->check_order) &&
               array_count(tasks) < options->jobs) {
            u32 index = state->check_order[next + array_count(tasks)];
            ProgramCheckTask task = {.module_index = index,
                                     .options      = *options};
            array_requires_size(task.closure, count);
            memset(task.closure, 0, count * sizeof(*task.closure));
            program_check_closure(program, index, core, task.closure);
            bool ready = true;
            for (u32 j = 0; j < count; ++j) {
                if (task.closure[j] &&
                    (claimed[j] || (j != index && program->modules[j].state !=
                                                      MODULE_Loaded))) {
                    ready = false;
                    break;
                }
            }
            if (!ready) {
                array_free(task.closure);
                break;
            }
            task.view         = *program;
            task.view.modules = NULL;
            array_requires_size(task.view.modules, count);
            for (u32 j = 0; j < count; ++j) {
                task.view.modules[j] = program->modules[j];
                if (task.closure[j]) {
                    claimed[j] = true;
                } else {
                    // Unrelated modules are not published in this task's view.
                    // Error-only global suggestions are recovered by serial
                    // retry.
                    task.view.modules[j].front_end = (FrontEndState){0};
                    task.view.modules[j].export_decl_indices = NULL;
                }
            }
            array_push(tasks, task);
        }
        array_free(claimed);
        if (array_count(tasks) == 0) {
            array_free(tasks);
            return error_runtime(
                "No dependency-ready module for semantic checking");
        }
        // The task array is now fixed: all program pointers remain stable.
        for (usize i = 0; i < array_count(tasks); ++i) {
            program_rebind_sema_programs(&tasks[i].view);
        }
        TaskRunStatus status = task_run(
            array_count(tasks), options->jobs, program_check_task, tasks);
        bool ok = status == TASK_RUN_OK;
        for (usize i = 0; i < array_count(tasks); ++i) {
            ProgramCheckTask* task = &tasks[i];
            // Workers only mutate their exclusive closure; publish after join.
            for (u32 j = 0; j < count; ++j) {
                if (task->closure[j]) {
                    program->modules[j] = task->view.modules[j];
                }
            }
            ok = ok && task->result.success;
            error_context_replay(&task->result.diagnostics);
            error_context_done(&task->result.diagnostics);
            if (array_count(task->result.phases) == 1) {
                program_task_result
                    ->phases[state->check_phase_slots[next + i]] =
                    task->result.phases[0];
            }
            array_free(task->result.phases);
            array_free(task->closure);
            array_free(task->view.modules);
        }
        next += array_count(tasks);
        array_free(tasks);
        program_rebind_sema_programs(program);
        if (!ok) {
            return false;
        }
    }
    return true;
}

internal bool
program_collect_module_dependencies(ProgramInfo*           program,
                                    const FrontEndOptions* options,
                                    Timing*                timing,
                                    u32                    owner_module_index,
                                    const Lexer*           lexer,
                                    const Ast*             ast,
                                    u32                    first_node,
                                    u32                    end_node);

internal bool program_load_module_by_path(ProgramInfo*           program,
                                          const FrontEndOptions* options,
                                          Timing*                timing,
                                          string                 qualified_name,
                                          cstr                   resolved_path);

internal bool program_load_implicit_core(ProgramInfo*           program,
                                         const FrontEndOptions* options,
                                         Timing*                timing,
                                         u32        owner_module_index,
                                         NerdSource current_source);

internal bool program_load_module_by_path(ProgramInfo*           program,
                                          const FrontEndOptions* options,
                                          Timing*                timing,
                                          string                 qualified_name,
                                          cstr                   resolved_path)
{
    u32 existing = program_find_module_by_path(program, resolved_path);
    if (existing != U32_MAX) {
        if (program->modules[existing].state == MODULE_Loading) {
            return error_runtime(
                "Module import cycle detected while loading %s", resolved_path);
        }
        return program->modules[existing].state == MODULE_Loaded ||
               program->modules[existing].state == MODULE_Discovered;
    }

    ModuleInfo module = {
        .qualified_name = program_copy_string(&program->arena, qualified_name),
        .resolved_path  = program_copy_cstr(&program->arena, resolved_path),
        .state          = MODULE_Loading,
    };
    array_push(program->modules, module);
    u32 module_index                 = (u32)array_count(program->modules) - 1;

    ModuleInfo*        current       = &program->modules[module_index];
    NerdSource         module_source = {0};
    ProgramParseEntry* cached = program_cached_parse(program, resolved_path);
    if (cached != NULL) {
        program_task_publish(&cached->result, timing);
        if (!cached->result.success) {
            current->state = MODULE_Failed;
            return false;
        }
        current->front_end    = cached->front_end;
        current->source_arena = cached->storage.arena;
        cached->adopted       = true;
        module_source         = cached->source;
    } else {
        string source = {0};
        if (options != NULL && options->module_source_loader != NULL) {
            options->module_source_loader(options->module_source_loader_data,
                                          current->resolved_path,
                                          &source);
        }
        if (source.data == NULL) {
            FileMap source_map = {0};
            source = filemap_load(current->resolved_path, &source_map);
            if (source.data == NULL) {
                current->state = MODULE_Failed;
                return error_runtime("Failed to load module source file: %s",
                                     current->resolved_path);
            }
            string source_text = program_copy_string(&program->arena, source);
            filemap_unload(&source_map);
            source = source_text;
        } else {
            source = program_copy_string(&program->arena, source);
        }

        module_source = (NerdSource){
            .source      = source,
            .source_path = s(current->resolved_path),
        };
        FrontEndOptions module_options =
            options ? *options : (FrontEndOptions){0};
        module_options.require_entry_point = false;

        if (!program_front_end_parse_module(program,
                                            module_source,
                                            &module_options,
                                            timing,
                                            &current->front_end)) {
            current->state = MODULE_Failed;
            return false;
        }
    }

    Lexer module_lexer = current->front_end.lexer;
    Ast   module_ast   = current->front_end.ast;
    if (!program_collect_module_dependencies(
            program,
            options,
            timing,
            module_index,
            &module_lexer,
            &module_ast,
            0,
            (u32)array_count(module_ast.nodes))) {
        program->modules[module_index].state = MODULE_Failed;
        return false;
    }
    if (!program_load_implicit_core(
            program, options, timing, module_index, module_source)) {
        program->modules[module_index].state = MODULE_Failed;
        return false;
    }

    if (program->load_state != NULL && program_task_result != NULL) {
        program_defer_check(program, module_index);
        return true;
    }

    if (!program_front_end_finish(
            program, module_index, options, timing, false)) {
        program->modules[module_index].state = MODULE_Failed;
        return false;
    }

    current = &program->modules[module_index];
    program_collect_module_exports(current);
    current->state = MODULE_Loaded;
    return true;
}

internal bool program_record_module_import(ProgramInfo* program,
                                           u32          owner_module_index,
                                           u32          import_module_index)
{
    if (owner_module_index >= array_count(program->modules) ||
        import_module_index >= array_count(program->modules) ||
        owner_module_index == import_module_index) {
        return true;
    }

    ModuleInfo* owner = &program->modules[owner_module_index];
    for (u32 i = 0; i < array_count(owner->imported_module_indices); ++i) {
        if (owner->imported_module_indices[i] == import_module_index) {
            return true;
        }
    }
    array_push(owner->imported_module_indices, import_module_index);
    return true;
}

internal bool program_load_implicit_core(ProgramInfo*           program,
                                         const FrontEndOptions* options,
                                         Timing*                timing,
                                         u32        owner_module_index,
                                         NerdSource current_source)
{
    if (owner_module_index >= array_count(program->modules) ||
        string_eq_cstr(program->modules[owner_module_index].qualified_name,
                       "core")) {
        return true;
    }

    Arena temp = {0};
    arena_init(&temp);
    ModuleResolveResult resolved = {0};
    ModuleResolveStatus status   = module_resolve_qualified(
        &temp, program->root_source, current_source, s("core"), &resolved);
    if (status != MRS_Found) {
        arena_done(&temp);
        return true;
    }

    build_progress_dependency(current_source.source_path,
                              s(resolved.resolved_path));
    bool ok = program_load_module_by_path(program,
                                          options,
                                          timing,
                                          s(resolved.qualified_name),
                                          resolved.resolved_path);
    u32  loaded_index =
        program_find_module_by_path(program, resolved.resolved_path);
    arena_done(&temp);
    if (!ok) {
        return false;
    }
    (void)loaded_index;
    return true;
}

internal bool
program_collect_module_dependencies(ProgramInfo*           program,
                                    const FrontEndOptions* options,
                                    Timing*                timing,
                                    u32                    owner_module_index,
                                    const Lexer*           lexer,
                                    const Ast*             ast,
                                    u32                    first_node,
                                    u32                    end_node)
{
    FrontEndOptions guard_options = options ? *options : (FrontEndOptions){0};
    guard_options.keywords =
        program->modules[owner_module_index].front_end.keywords;
    if (program->load_state != NULL) {
        Array(ProgramParseEntry*) pending = NULL;
        program_prefetch_imports(
            program, options, lexer, ast, first_node, end_node, &pending);
        u32 jobs = options->jobs;
        if (options->auto_jobs) {
            CompilerTaskWork work = {0};
            for (usize i = 0; i < array_count(pending); ++i) {
                compiler_task_work_add(&work, pending[i]->source.source.count);
            }
            jobs = compiler_task_jobs(jobs, work, COMPILER_PARSE_GRAIN);
            program_task_policy(
                "parse", options->jobs, jobs, work, COMPILER_PARSE_GRAIN);
        }
        TaskRunStatus status =
            task_run(array_count(pending), jobs, program_parse_task, pending);
        array_free(pending);
        if (status == TASK_RUN_START_FAILED) {
            return error_runtime("Failed to start parser workers");
        }
    }
    for (u32 i = first_node; i < end_node; ++i) {
        const AstNode* node = &ast->nodes[i];
        if (node->kind == AK_TopOn) {
            const AstTopOnInfo* info = &ast->top_ons[node->a];
            if (info->is_assert) {
                if (!program_validate_top_on_assertion(
                        &guard_options, lexer, ast, node)) {
                    return false;
                }
                continue;
            }
            const AstNode* body = &ast->nodes[info->body_node_index];
            ASSERT(body->kind == AK_Block, "Expected top-level on body block");
            if (program_top_on_is_enabled(&guard_options, lexer, ast, node) &&
                !program_collect_module_dependencies(program,
                                                     options,
                                                     timing,
                                                     owner_module_index,
                                                     lexer,
                                                     ast,
                                                     body->a,
                                                     body->b)) {
                return false;
            }
            i = body->b - 1;
            continue;
        }

        if (node->kind != AK_ModRef) {
            continue;
        }

        const AstModulePath* path = &ast->module_paths[node->a];
        Arena                temp = {0};
        arena_init(&temp);
        ModuleResolveResult resolved = {0};
        ModuleResolveStatus status   = module_resolve_path(
            &temp, program->root_source, lexer, ast, path, &resolved);
        if (status != MRS_Found) {
            arena_done(&temp);
            continue;
        }

        string qualified_name = s(resolved.qualified_name);
        build_progress_dependency(lexer->source.source_path,
                                  s(resolved.resolved_path));
        bool ok = program_load_module_by_path(
            program, options, timing, qualified_name, resolved.resolved_path);
        u32 loaded_index =
            program_find_module_by_path(program, resolved.resolved_path);
        arena_done(&temp);
        if (!ok) {
            return false;
        }
        if (loaded_index != U32_MAX &&
            !program_record_module_import(
                program, owner_module_index, loaded_index)) {
            return false;
        }
    }

    return true;
}

// Every module has been parsed and none has been checked: blank out the
// imported declarations that the program cannot reach and parse those modules
// again, so checking, lowering and rendering never see them.
internal bool program_prune_unused_decls(ProgramInfo*           program,
                                         const FrontEndOptions* options)
{
    TimingProbe     probe = timing_probe_begin();
    ThreadTimePoint start = thread_time_now();

    u32 core              = U32_MAX;
    for (u32 i = 0; i < array_count(program->modules); ++i) {
        if (string_eq_cstr(program->modules[i].qualified_name, "core")) {
            core = i;
            break;
        }
    }
    u32 pruned_count = 0;
    Array(string) sources =
        front_end_prune_unused_decls(program,
                                     program->root_module_index,
                                     core,
                                     &program->arena,
                                     &pruned_count);

    bool ok = true;
    for (u32 i = 0; ok && i < array_count(sources); ++i) {
        if (sources[i].data == NULL) {
            continue;
        }
        ModuleInfo* module                 = &program->modules[i];
        // Keep the path and part fragments: fragments still view the original
        // text, so any rendered source line shows what the user wrote.
        NerdSource  source                 = module->front_end.lexer.source;
        source.source                      = sources[i];
        FrontEndOptions module_options     = *options;
        module_options.require_entry_point = false;
        front_end_results_done(&module->front_end);
        ok = program_front_end_parse_only(
            source, &module_options, NULL, &module->front_end);
    }
    array_free(sources);

    ThreadTimePoint end = thread_time_now();
    if (program_task_result != NULL) {
        array_push(program_task_result->phases,
                   ((ProgramPhaseResult){
                       .phase    = COMPILER_PHASE_PRUNE,
                       .probe    = timing_probe_finish(probe),
                       .duration = thread_time_elapsed(start, end),
                       .success  = ok,
                   }));
    }
    return ok;
}

internal bool program_front_end_attempt(NerdSource             source,
                                        const FrontEndOptions* options,
                                        Timing*                timing,
                                        ProgramInfo*           out_program)
{
    FrontEndOptions effective_options =
        options ? *options : (FrontEndOptions){0};
    if (options == NULL) {
        effective_options.require_entry_point = true;
    }

    ProgramInfo program = {
        .root_source       = source,
        .root_module_index = 0,
    };
    arena_init(&program.arena);
    if ((effective_options.jobs > 1 || effective_options.prune_unused_decls) &&
        !effective_options.verbose &&
        effective_options.module_source_loader == NULL &&
        getenv("NERD_MEMORY_PROFILE") == NULL) {
        program.load_state  = ALLOC(sizeof(*program.load_state));
        *program.load_state = (ProgramLoadState){0};
    }

    NerdSource effective_source = {0};
    if (!program_expand_part_root(&program, source, &effective_source)) {
        program_info_done(&program);
        return false;
    }
    source              = effective_source;
    program.root_source = source;
    if (effective_options.module_root_source_path.count > 0) {
        program.root_source.source_path =
            effective_options.module_root_source_path;
    }

    ModuleInfo root_module = {
        .qualified_name =
            source.source_path.count > 0
                ? program_copy_string(&program.arena,
                                      path_stem(source.source_path))
                : s("root"),
        .resolved_path = source.source_path.count > 0
                             ? program_copy_cstr_from_string(&program.arena,
                                                             source.source_path)
                             : "<memory>",
        .state         = MODULE_Loading,
    };
    array_push(program.modules, root_module);

    if (!program_front_end_parse_module(
            &program,
            source,
            &effective_options,
            timing,
            &program.modules[program.root_module_index].front_end)) {
        program.modules[program.root_module_index].state = MODULE_Failed;
        program_info_done(&program);
        return false;
    }

    Lexer root_lexer =
        program.modules[program.root_module_index].front_end.lexer;
    Ast root_ast = program.modules[program.root_module_index].front_end.ast;

    if (!program_collect_module_dependencies(
            &program,
            &effective_options,
            timing,
            program.root_module_index,
            &root_lexer,
            &root_ast,
            0,
            (u32)array_count(root_ast.nodes))) {
        program.modules[program.root_module_index].state = MODULE_Failed;
        program_info_done(&program);
        return false;
    }
    if (!program_load_implicit_core(&program,
                                    &effective_options,
                                    timing,
                                    program.root_module_index,
                                    source)) {
        program.modules[program.root_module_index].state = MODULE_Failed;
        program_info_done(&program);
        return false;
    }

    if (program.load_state != NULL && program_task_result != NULL) {
        program_defer_check(&program, program.root_module_index);
        if (effective_options.prune_unused_decls &&
            !program_prune_unused_decls(&program, &effective_options)) {
            program_info_done(&program);
            return false;
        }
        if (!program_check_discovered(&program, &effective_options)) {
            program_info_done(&program);
            return false;
        }
    } else {
        if (!program_front_end_finish(&program,
                                      program.root_module_index,
                                      &effective_options,
                                      timing,
                                      effective_options.require_entry_point)) {
            program.modules[program.root_module_index].state = MODULE_Failed;
            if (effective_options.keep_partial_results && out_program != NULL) {
                *out_program = program;
                program_rebind_sema_programs(out_program);
                return false;
            }
            program_info_done(&program);
            return false;
        }

        program_collect_module_exports(
            &program.modules[program.root_module_index]);
        program.modules[program.root_module_index].state = MODULE_Loaded;
    }

    if (!program_compose_build_settings(&program) ||
        !program_front_end_generate_hir(&program, &effective_options, timing)) {
        program.modules[program.root_module_index].state = MODULE_Failed;
        program_info_done(&program);
        return false;
    }

    program_load_state_done(&program);
    if (out_program != NULL) {
        *out_program = program;
        program_rebind_sema_programs(out_program);
    } else {
        program_info_done(&program);
    }
    return true;
}

bool front_end_program(NerdSource             source,
                       const FrontEndOptions* options,
                       Timing*                timing,
                       ProgramInfo*           out_program)
{
    // Pruning needs every module parsed before any is checked, which is the
    // deferred discovery path, so it runs even for a single job. Tooling and
    // verbose dumps keep the full serial analysis. NERD_PRUNE=0 disables it.
    cstr prune_env = getenv("NERD_PRUNE");
    bool prune     = options != NULL && options->prune_unused_decls &&
                 !(prune_env != NULL && strcmp(prune_env, "0") == 0);
    if (options == NULL || (options->jobs <= 1 && !prune) || options->verbose ||
        options->module_source_loader != NULL ||
        options->keep_partial_results || options->keep_decl_error_results ||
        getenv("NERD_MEMORY_PROFILE") != NULL) {
        FrontEndOptions serial =
            options ? *options : (FrontEndOptions){.require_entry_point = true};
        serial.jobs               = 1;
        serial.prune_unused_decls = false;
        return program_front_end_attempt(source, &serial, timing, out_program);
    }
    FrontEndOptions attempt    = *options;
    attempt.prune_unused_decls = prune;
    if (attempt.jobs == 0) {
        attempt.jobs = 1;
    }
    // Discovery can encounter a later parse error before an earlier semantic
    // error. Publish nothing until success; on failure rerun the original DFS
    // path, preserving diagnostic choice, ordering and partial-result behavior.
    ProgramTaskResult result = {0};
    error_context_init(&result.diagnostics, error_system_mode(), true);
    ErrorContext*      previous = error_context_select(&result.diagnostics);
    ProgramTaskResult* previous_task = program_task_result;
    program_task_result              = &result;
    ProgramInfo program              = {0};
    // The program frees its root's fragments, including after a failed
    // attempt. Give this attempt its own copy so a serial retry still has the
    // caller's array; on success the copy replaces it.
    NerdSource  attempt_source       = source;
    if (source.fragments != NULL) {
        attempt_source.fragments = NULL;
        array_requires_size(attempt_source.fragments,
                            array_count(source.fragments));
        memcpy(attempt_source.fragments,
               source.fragments,
               array_count(source.fragments) * sizeof(*source.fragments));
    }
    bool ok =
        program_front_end_attempt(attempt_source, &attempt, NULL, &program);
    program_task_result = previous_task;
    error_context_select(previous);
    if (!ok) {
        // A failed pruned attempt is rerun in full, so a program that fails
        // reports exactly the diagnostics an unpruned build would.
        error_context_done(&result.diagnostics);
        array_free(result.phases);
        FrontEndOptions serial    = *options;
        serial.jobs               = 1;
        serial.prune_unused_decls = false;
        return program_front_end_attempt(source, &serial, timing, out_program);
    }
    program_task_publish(&result, timing);
    array_free(source.fragments);
    if (out_program != NULL) {
        *out_program = program;
        program_rebind_sema_programs(out_program);
    } else {
        program_info_done(&program);
    }
    return true;
}

void program_info_done(ProgramInfo* program)
{
    program_load_state_done(program);
    lex_line_indexes_done(&program->line_indexes);
    for (u32 i = 0; i < array_count(program->modules); ++i) {
        ModuleInfo* module = &program->modules[i];
        array_free(module->imported_module_indices);
        array_free(module->export_decl_indices);
        array_free(module->front_end.lexer.source.fragments);
        front_end_results_done(&module->front_end);
        if (module->source_arena.data != NULL) {
            arena_done(&module->source_arena);
        }
        if (module->source_map.data != NULL) {
            filemap_unload(&module->source_map);
        }
    }
    array_free(program->library_paths);
    array_free(program->modules);
    arena_done(&program->arena);
    *program = (ProgramInfo){0};
}

//------------------------------------------------------------------------------
