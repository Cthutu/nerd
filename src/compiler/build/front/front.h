//------------------------------------------------------------------------------
// Compiler front-end module
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#pragma once

#include <compiler/build/build.h>

//------------------------------------------------------------------------------

void front_end_collect_build_settings(FrontEndState*         state,
                                      const FrontEndOptions* options);

bool front_end(NerdSource             source,
               const FrontEndOptions* options,
               Timing*                timing,
               FrontEndState*         out_results);

bool front_end_program(NerdSource             source,
                       const FrontEndOptions* options,
                       Timing*                timing,
                       ProgramInfo*           out_program);

// Find the top-level declarations of imported modules that the program cannot
// reach (see prune.c). Returns one source per module: a copy with those
// declarations blanked out, or an empty string when nothing was pruned.
Array(string) front_end_prune_unused_decls(ProgramInfo* program,
                                           u32          root_module_index,
                                           u32          core_module_index,
                                           Arena*       arena,
                                           u32*         out_pruned_count);

bool front_end_product_is_available(FrontEndProductState state);
bool front_end_product_is_complete(FrontEndProductState state);
cstr front_end_product_state_name(FrontEndProductState state);
void front_end_results_done(FrontEndState* results);
void program_info_done(ProgramInfo* program);
