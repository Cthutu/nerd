//------------------------------------------------------------------------------
// Whole-program pruning of unreachable imported declarations
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------
//
// Large generated bindings such as std.vulkan declare tens of thousands of
// types, constants and foreign functions, while a program typically uses a few
// dozen. Semantic analysis, HIR lowering and LLVM rendering all scale with the
// number of declarations, so an unused binding still costs a great deal.
//
// Once every module of a program has been parsed, and before any of them is
// checked, this pass finds the top-level declarations of imported modules
// that the program could reach. Reachability is name-based and deliberately
// conservative: a declaration is reachable when any reachable code mentions a
// symbol with the same name, in any module. Unreachable declarations are then
// blanked out of their module's source with spaces (newlines are kept, so
// every byte offset, line and column is unchanged) and the module is parsed
// again. Later stages simply never see them.
//
// Roots are everything in the root module and in core, plus every top-level
// item that is not a plain declaration: impls, uses, tests, build blocks,
// top-level `on` blocks, traits, globals, and constants whose initialisers
// call functions. Removing any of those could change behaviour rather than
// just compile time.
//------------------------------------------------------------------------------

#include <compiler/build/front/front.h>
#include <compiler/internal.h>

//------------------------------------------------------------------------------
// Reachability units

typedef struct {
    u32  module_index;
    u32  first_token; // End-exclusive token range scanned and blanked.
    u32  end_token;
    u32  next_same_name; // Next prunable unit with the same name, or U32_MAX.
    bool prunable;       // Roots are never blanked.
    bool live;
} PruneUnit;

// Name table entry: prunable units waiting for their name to be referenced.
typedef struct {
    u32  head;
    bool referenced;
} PruneName;

typedef struct {
    Array(PruneUnit) units;
    Array(u32) worklist;
    Map names; // Symbol name -> PruneName.
    // Per-module mapping from token index to symbol handle (U32_MAX when the
    // token is not a symbol), built lazily on first use.
    Array(Array(u32)) token_symbols;
} PruneState;

internal PruneName* prune_name_entry(PruneState* state, string name)
{
    bool       created = false;
    PruneName* entry   = map_entry(&state->names, name, &created);
    if (created) {
        *entry = (PruneName){.head = U32_MAX, .referenced = false};
    }
    return entry;
}

internal const u32*
prune_token_symbols(PruneState* state, u32 module_index, const Lexer* lexer)
{
    if (state->token_symbols[module_index] != NULL) {
        return state->token_symbols[module_index];
    }
    Array(u32) symbols = NULL;
    usize token_count  = array_count(lexer->tokens);
    array_requires_size(symbols, token_count);
    u32 next_symbol = 0;
    for (usize i = 0; i < token_count; ++i) {
        if (lexer->tokens[i].kind == TK_Symbol &&
            next_symbol < array_count(lexer->symbol_handles)) {
            symbols[i] = lexer->symbol_handles[next_symbol++];
        } else {
            symbols[i] = U32_MAX;
        }
    }
    state->token_symbols[module_index] = symbols;
    return symbols;
}

internal void prune_add_unit(PruneState* state,
                             u32         module_index,
                             u32         first_token,
                             u32         end_token,
                             string      name,
                             bool        prunable)
{
    if (first_token >= end_token) {
        return;
    }
    u32 unit_index = (u32)array_count(state->units);
    array_push(state->units,
               ((PruneUnit){
                   .module_index   = module_index,
                   .first_token    = first_token,
                   .end_token      = end_token,
                   .next_same_name = U32_MAX,
                   .prunable       = prunable,
                   .live           = !prunable,
               }));
    if (prunable) {
        PruneName* entry                        = prune_name_entry(state, name);
        state->units[unit_index].next_same_name = entry->head;
        entry->head                             = unit_index;
    } else {
        array_push(state->worklist, unit_index);
    }
}

//------------------------------------------------------------------------------
// Item classification

// True when a node range contains a call, which might have side effects when
// a constant is initialised.
internal bool prune_range_has_call(const Ast* ast, u32 first_node, u32 end_node)
{
    for (u32 i = first_node; i < end_node; ++i) {
        if (ast->nodes[i].kind == AK_Call) {
            return true;
        }
    }
    return false;
}

// Classify `name :: value`, `name : T : value` and variable bindings. Only
// constants, functions, types and foreign functions are prunable.
internal bool prune_binding_is_prunable(const Ast* ast,
                                        u32        first_node,
                                        u32        end_node,
                                        u32        symbol_handle)
{
    // The item's own binding is emitted after its value, so the last matching
    // binding node in the range is the declaration itself rather than a local.
    u32 decl_node = U32_MAX;
    for (u32 i = end_node; i-- > first_node;) {
        const AstNode* node = &ast->nodes[i];
        if ((node->kind == AK_Bind || node->kind == AK_Variable) &&
            node->a == symbol_handle) {
            decl_node = i;
            break;
        }
    }
    if (decl_node == U32_MAX || ast->nodes[decl_node].kind != AK_Bind) {
        // Globals keep their initialisers' side effects and identity.
        return false;
    }

    u32 value_index = ast->nodes[decl_node].b;
    if (value_index >= array_count(ast->nodes)) {
        return false;
    }
    if (ast->nodes[value_index].kind == AK_AnnotatedValue) {
        value_index = ast->nodes[value_index].b;
    }
    while (value_index < array_count(ast->nodes) &&
           (ast->nodes[value_index].kind == AK_Expression ||
            ast->nodes[value_index].kind == AK_Statement)) {
        value_index = ast->nodes[value_index].a;
    }
    if (value_index >= array_count(ast->nodes)) {
        return false;
    }

    switch (ast->nodes[value_index].kind) {
    case AK_FnDef:
    case AK_FfiDef:
    case AK_CompoundFn:
        return true;
    case AK_ModRef:
    case AK_Trait:
    case AK_ZeroInit:
    case AK_Undefined:
        return false;
    default:
        return !prune_range_has_call(ast, first_node, end_node);
    }
}

// Split `ffi library { ... }` into one prunable unit per foreign function. The
// header and closing brace stay as a root, so an empty block remains valid.
internal void prune_add_ffi_item(PruneState*       state,
                                 u32               module_index,
                                 const Lexer*      lexer,
                                 const Ast*        ast,
                                 const AstTopItem* item,
                                 u32               unit_first_token,
                                 u32               keyword_token)
{
    Array(u32) members = NULL;
    for (u32 i = item->first_node; i < item->end_node; ++i) {
        if (ast->nodes[i].kind == AK_FfiDef) {
            array_push(members, ast->nodes[i].a);
        }
    }
    if (array_count(members) == 0) {
        prune_add_unit(state,
                       module_index,
                       unit_first_token,
                       item->end_token,
                       (string){0},
                       false);
        array_free(members);
        return;
    }

    u32  first_symbol = ast->ffi_infos[members[0]].symbol_token_index;
    bool is_block     = false;
    for (u32 t = keyword_token + 1; t < first_symbol; ++t) {
        if (lexer->tokens[t].kind == TK_LBrace) {
            is_block = true;
            break;
        }
    }
    if (!is_block) {
        const AstFfiInfo* info = &ast->ffi_infos[members[0]];
        prune_add_unit(state,
                       module_index,
                       unit_first_token,
                       item->end_token,
                       lex_symbol(lexer, info->symbol_handle),
                       true);
        array_free(members);
        return;
    }

    // Each member runs from its name (or `pub`) to the next member's start.
    Array(u32) starts = NULL;
    for (usize i = 0; i < array_count(members); ++i) {
        u32 start = ast->ffi_infos[members[i]].symbol_token_index;
        if (start > 0 && lexer->tokens[start - 1].kind == TK_pub) {
            start -= 1;
        }
        array_push(starts, start);
    }
    prune_add_unit(
        state, module_index, unit_first_token, starts[0], (string){0}, false);
    for (usize i = 0; i < array_count(members); ++i) {
        u32 end =
            i + 1 < array_count(members) ? starts[i + 1] : item->end_token - 1;
        prune_add_unit(
            state,
            module_index,
            starts[i],
            end,
            lex_symbol(lexer, ast->ffi_infos[members[i]].symbol_handle),
            true);
    }
    array_free(starts);
    array_free(members);
}

internal void prune_add_module_items(PruneState*  state,
                                     u32          module_index,
                                     const Lexer* lexer,
                                     const Ast*   ast,
                                     bool         prunable_module)
{
    u32 token_count   = (u32)array_count(lexer->tokens);
    u32 pending_start = U32_MAX; // Pragmas attach to the following item.
    for (usize i = 0; i < array_count(ast->top_items); ++i) {
        const AstTopItem* item = &ast->top_items[i];
        u32               first =
            pending_start != U32_MAX ? pending_start : item->first_token;
        pending_start = U32_MAX;
        if (item->end_token > token_count) {
            // Malformed extents: keep the module whole.
            prune_add_unit(
                state, module_index, first, token_count, (string){0}, false);
            continue;
        }
        if (!prunable_module) {
            prune_add_unit(state,
                           module_index,
                           first,
                           item->end_token,
                           (string){0},
                           false);
            continue;
        }

        u32 head = item->first_token;
        if (head < item->end_token && lexer->tokens[head].kind == TK_pub) {
            head += 1;
        }
        if (head >= item->end_token) {
            prune_add_unit(state,
                           module_index,
                           first,
                           item->end_token,
                           (string){0},
                           false);
            continue;
        }

        TokenKind kind = lexer->tokens[head].kind;
        if (kind == TK_pragma) {
            pending_start = first;
            continue;
        }
        if (kind == TK_ffi) {
            prune_add_ffi_item(
                state, module_index, lexer, ast, item, first, head);
            continue;
        }
        if (kind == TK_Symbol && head + 1 < item->end_token &&
            lexer->tokens[head + 1].kind == TK_Colon) {
            const u32* symbols =
                prune_token_symbols(state, module_index, lexer);
            u32  symbol   = symbols[head];
            bool prunable = symbol != U32_MAX &&
                            prune_binding_is_prunable(
                                ast, item->first_node, item->end_node, symbol);
            prune_add_unit(state,
                           module_index,
                           first,
                           item->end_token,
                           prunable ? lex_symbol(lexer, symbol) : (string){0},
                           prunable);
            continue;
        }
        prune_add_unit(
            state, module_index, first, item->end_token, (string){0}, false);
    }
    if (pending_start != U32_MAX) {
        prune_add_unit(state,
                       module_index,
                       pending_start,
                       token_count,
                       (string){0},
                       false);
    }
}

//------------------------------------------------------------------------------
// Fixpoint

internal void prune_mark_reachable(PruneState* state, ProgramInfo* program)
{
    while (array_count(state->worklist) > 0) {
        u32 unit_index = state->worklist[array_count(state->worklist) - 1];
        array_pop(state->worklist);
        PruneUnit    unit = state->units[unit_index];
        const Lexer* lexer =
            &program->modules[unit.module_index].front_end.lexer;
        const u32* symbols =
            prune_token_symbols(state, unit.module_index, lexer);
        for (u32 t = unit.first_token; t < unit.end_token; ++t) {
            if (symbols[t] == U32_MAX) {
                continue;
            }
            PruneName* entry =
                prune_name_entry(state, lex_symbol(lexer, symbols[t]));
            if (entry->referenced) {
                continue;
            }
            entry->referenced = true;
            u32 next          = entry->head;
            entry->head       = U32_MAX;
            while (next != U32_MAX) {
                PruneUnit* waiting = &state->units[next];
                u32        after   = waiting->next_same_name;
                if (!waiting->live) {
                    waiting->live = true;
                    array_push(state->worklist, next);
                }
                next = after;
            }
        }
    }
}

//------------------------------------------------------------------------------
// Public entry point

Array(string) front_end_prune_unused_decls(ProgramInfo* program,
                                           u32          root_module_index,
                                           u32          core_module_index,
                                           Arena*       arena,
                                           u32*         out_pruned_count)
{
    usize      module_count = array_count(program->modules);
    PruneState state        = {0};
    _map_init(&state.names, sizeof(PruneName), 1024);
    array_requires_size(state.token_symbols, module_count);
    memset(state.token_symbols, 0, module_count * sizeof(*state.token_symbols));

    for (u32 m = 0; m < module_count; ++m) {
        const FrontEndState* front_end = &program->modules[m].front_end;
        bool prunable = m != root_module_index && m != core_module_index;
        prune_add_module_items(
            &state, m, &front_end->lexer, &front_end->ast, prunable);
    }
    prune_mark_reachable(&state, program);

    // Blank every unreachable unit, keeping line breaks so offsets, lines and
    // columns of the surviving code are unchanged.
    Array(string) sources = NULL;
    array_requires_size(sources, module_count);
    memset(sources, 0, module_count * sizeof(*sources));
    u32 pruned = 0;
    for (usize i = 0; i < array_count(state.units); ++i) {
        const PruneUnit* unit = &state.units[i];
        if (unit->live) {
            continue;
        }
        const Lexer* lexer =
            &program->modules[unit->module_index].front_end.lexer;
        string* out = &sources[unit->module_index];
        if (out->data == NULL) {
            string original = lexer->source.source;
            u8*    copy     = (u8*)arena_alloc(arena, original.count);
            memcpy(copy, original.data, original.count);
            *out = (string){.data = copy, .count = original.count};
        }
        usize start = lexer->tokens[unit->first_token].offset;
        usize end =
            lex_token_end_offset(lexer, &lexer->tokens[unit->end_token - 1]);
        for (usize b = start; b < end && b < out->count; ++b) {
            u8 ch = out->data[b];
            if (ch != '\n' && ch != '\r') {
                ((u8*)out->data)[b] = ' ';
            }
        }
        pruned += 1;
    }

    for (usize m = 0; m < module_count; ++m) {
        array_free(state.token_symbols[m]);
    }
    array_free(state.token_symbols);
    array_free(state.worklist);
    array_free(state.units);
    map_done(&state.names);
    if (out_pruned_count != NULL) {
        *out_pruned_count = pruned;
    }
    return sources;
}
