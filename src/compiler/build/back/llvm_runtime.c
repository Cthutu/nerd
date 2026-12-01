//------------------------------------------------------------------------------
// LLVM runtime glue for the executable backend
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#include <compiler/build/back/llvm_runtime.h>
#include <compiler/error/error.h>
#include <stdio.h>

//------------------------------------------------------------------------------

static const unsigned char g_nrt_object[] = {
#embed "../../../../_obj/runtime/nrt.o"
};

static const unsigned char g_nrt_pic_object[] = {
#embed "../../../../_obj/runtime/nrt.pic.o"
};

#if OS_LINUX
static const unsigned char g_nrt_executable_object[] = {
#    embed "../../../../_obj/runtime/nrt.exe.o"
};
#endif

internal bool back_end_llvm_runtime_write_bytes(cstr                 path,
                                                const unsigned char* bytes,
                                                usize                count)
{
    FILE* file = fopen(path, "wb");
    if (!file) {
        return error_runtime("Failed to open file for writing: %s", path);
    }

    usize written      = fwrite(bytes, 1, count, file);
    bool  close_failed = fclose(file) != 0;
    if (written != count || close_failed) {
        return error_runtime("Failed to write file: %s", path);
    }
    return true;
}

bool back_end_llvm_runtime_write_object(cstr path)
{
    return back_end_llvm_runtime_write_bytes(
        path, g_nrt_object, sizeof(g_nrt_object));
}

bool back_end_llvm_runtime_write_pic_object(cstr path)
{
    return back_end_llvm_runtime_write_bytes(
        path, g_nrt_pic_object, sizeof(g_nrt_pic_object));
}

bool back_end_llvm_runtime_write_executable_object(cstr path)
{
#if OS_LINUX
    return back_end_llvm_runtime_write_bytes(
        path, g_nrt_executable_object, sizeof(g_nrt_executable_object));
#else
    return back_end_llvm_runtime_write_pic_object(path);
#endif
}

BackEndRootMainInfo
back_end_llvm_runtime_root_main_info(const FrontEndState* root)
{
    BackEndRootMainInfo info  = {0};
    const Hir*          hir   = &root->hir;
    const Lexer*        lexer = &root->lexer;
    const Sema*         sema  = &root->sema;
    for (u32 i = 0; i < array_count(hir->bindings); ++i) {
        const HirBinding* binding = &hir->bindings[i];
        if (binding->kind != HIR_BINDING_Function ||
            binding->target_index >= array_count(hir->functions) ||
            !string_eq_cstr(lex_symbol(lexer, binding->symbol_handle),
                            "main")) {
            continue;
        }

        const HirFunction* function = &hir->functions[binding->target_index];
        if (function->type_index >= array_count(sema->types) ||
            sema->types[function->type_index].kind != STK_Function) {
            return info;
        }
        const SemaType* fn_type     = &sema->types[function->type_index];
        u32             return_type = fn_type->return_type;
        info.returns_void = return_type < array_count(sema->types) &&
                            (sema->types[return_type].kind == STK_Void ||
                             sema->types[return_type].kind == STK_Never);
        if (return_type < array_count(sema->types)) {
            const SemaType* type = &sema->types[return_type];
            info.returns_status  = type->kind == STK_Enum &&
                                   (type->flags & (STF_Optional | STF_Result));
        }
        info.takes_args = fn_type->param_count == 1;
        // The host entry point returns i32, but Nerd main may return any
        // integer width. Calling a narrow main as i32 reads undefined bits.
        if (return_type < array_count(sema->types)) {
            switch (sema->types[return_type].kind) {
            case STK_I8:
            case STK_U8:
                info.return_bits = 8;
                break;
            case STK_I16:
            case STK_U16:
                info.return_bits = 16;
                break;
            case STK_I64:
            case STK_U64:
            case STK_Isize:
            case STK_Usize:
                info.return_bits = 64;
                break;
            default:
                info.return_bits = 32;
                break;
            }
            SemaTypeKind kind  = sema->types[return_type].kind;
            info.return_signed = kind == STK_I8 || kind == STK_I16 ||
                                 kind == STK_I32 || kind == STK_I64 ||
                                 kind == STK_Isize;
        }
        return info;
    }
    return info;
}

BackEndCoreLifecycleInfo
back_end_llvm_runtime_core_lifecycle_info(const ProgramInfo* program)
{
    BackEndCoreLifecycleInfo info = {
        .module_index        = U32_MAX,
        .init_function_index = U32_MAX,
        .done_function_index = U32_MAX,
    };
    if (program == NULL) {
        return info;
    }

    for (u32 module_index = 0; module_index < array_count(program->modules);
         ++module_index) {
        const ModuleInfo* module = &program->modules[module_index];
        if (!string_eq_cstr(module->qualified_name, "core")) {
            continue;
        }

        const Hir*   hir   = &module->front_end.hir;
        const Lexer* lexer = &module->front_end.lexer;
        info.module_index  = module_index;
        for (u32 i = 0; i < array_count(hir->bindings); ++i) {
            const HirBinding* binding = &hir->bindings[i];
            if (binding->kind != HIR_BINDING_Function ||
                binding->target_index >= array_count(hir->functions)) {
                continue;
            }
            string name = lex_symbol(lexer, binding->symbol_handle);
            if (string_eq_cstr(name, "core_init")) {
                info.init_function_index = binding->target_index;
            } else if (string_eq_cstr(name, "core_done")) {
                info.done_function_index = binding->target_index;
            }
        }
        break;
    }
    return info;
}

internal bool
back_end_core_lifecycle_is_available(BackEndCoreLifecycleInfo info)
{
    return info.module_index != U32_MAX &&
           info.init_function_index != U32_MAX &&
           info.done_function_index != U32_MAX;
}

internal void back_end_append_core_function_name(StringBuilder* sb,
                                                 u32            module_index,
                                                 u32            function_index)
{
    if (module_index == 0) {
        sb_format(sb, "@fn.%u", function_index);
    } else {
        sb_format(sb, "@m%u.fn.%u", module_index, function_index);
    }
}

internal void
back_end_append_core_lifecycle_declarations(StringBuilder*           sb,
                                            BackEndCoreLifecycleInfo info)
{
    if (!back_end_core_lifecycle_is_available(info)) {
        return;
    }
    sb_append_cstr(sb, "declare void ");
    back_end_append_core_function_name(
        sb, info.module_index, info.init_function_index);
    sb_append_cstr(sb, "()\ndeclare void ");
    back_end_append_core_function_name(
        sb, info.module_index, info.done_function_index);
    sb_append_cstr(sb, "()\n");
}

internal void back_end_append_core_lifecycle_call(StringBuilder*           sb,
                                                  BackEndCoreLifecycleInfo info,
                                                  bool initialise)
{
    if (!back_end_core_lifecycle_is_available(info)) {
        return;
    }
    sb_append_cstr(sb, "  call void ");
    back_end_append_core_function_name(sb,
                                       info.module_index,
                                       initialise ? info.init_function_index
                                                  : info.done_function_index);
    sb_append_cstr(sb, "()\n");
}

internal void back_end_append_main_return_type(StringBuilder*      sb,
                                               BackEndRootMainInfo info)
{
    if (info.returns_status) {
        sb_append_cstr(sb, "i32");
    } else if (info.returns_void) {
        sb_append_cstr(sb, "void");
    } else {
        sb_format(sb, "i%u", info.return_bits);
    }
}

internal void back_end_append_typed_main_call(StringBuilder*      sb,
                                              BackEndRootMainInfo info)
{
    sb_append_cstr(sb, "  ");
    if (!info.returns_void) {
        sb_append_cstr(sb,
                       info.return_bits == 32 || info.returns_status
                           ? "%result = "
                           : "%main.result = ");
    }
    sb_append_cstr(sb, "call ");
    back_end_append_main_return_type(sb, info);
    if (info.returns_status) {
        sb_append_cstr(sb,
                       info.takes_args
                           ? " @$main.status({ ptr, i64 } %arg.slice.1)\n"
                           : " @$main.status()\n");
    } else {
        sb_append_cstr(sb,
                       info.takes_args ? " @$main({ ptr, i64 } %arg.slice.1)\n"
                                       : " @$main()\n");
    }
    if (!info.returns_status && !info.returns_void && info.return_bits != 32) {
        sb_format(sb,
                  "  %%result = %s i%u %%main.result to i32\n",
                  info.return_bits > 32 ? "trunc"
                  : info.return_signed  ? "sext"
                                        : "zext",
                  info.return_bits);
    }
}

internal void back_end_append_main_call(StringBuilder*      sb,
                                        BackEndRootMainInfo main_info)
{
    if (!main_info.takes_args) {
        back_end_append_typed_main_call(sb, main_info);
        return;
    }

    sb_append_cstr(sb,
                   "  %args = alloca { ptr, i64 }, i64 %argc64\n"
                   "  br label %args.loop\n"
                   "\n"
                   "args.loop:\n"
                   "  %i = phi i64 [ 0, %entry ], [ %next, %args.body ]\n"
                   "  %more = icmp ult i64 %i, %argc64\n"
                   "  br i1 %more, label %args.body, label %args.done\n"
                   "\n"
                   "args.body:\n"
                   "  %argv.slot = getelementptr ptr, ptr %argv, i64 %i\n"
                   "  %arg.data = load ptr, ptr %argv.slot\n"
                   "  %arg.count = call i64 @strlen(ptr %arg.data)\n"
                   "  %arg.slot = getelementptr { ptr, i64 }, ptr %args, i64 "
                   "%i\n"
                   "  %arg.data.slot = getelementptr { ptr, i64 }, ptr "
                   "%arg.slot, i32 0, i32 0\n"
                   "  store ptr %arg.data, ptr %arg.data.slot\n"
                   "  %arg.count.slot = getelementptr { ptr, i64 }, ptr "
                   "%arg.slot, i32 0, i32 1\n"
                   "  store i64 %arg.count, ptr %arg.count.slot\n"
                   "  %next = add i64 %i, 1\n"
                   "  br label %args.loop\n"
                   "\n"
                   "args.done:\n");
    sb_append_cstr(sb,
                   "  %arg.slice = insertvalue { ptr, i64 } zeroinitializer, "
                   "ptr %args, 0\n"
                   "  %arg.slice.1 = insertvalue { ptr, i64 } %arg.slice, "
                   "i64 %argc64, 1\n");
    back_end_append_typed_main_call(sb, main_info);
}

internal string
back_end_llvm_runtime_console_epilogue(Arena*                   arena,
                                       BackEndRootMainInfo      main_info,
                                       BackEndCoreLifecycleInfo core_lifecycle)
{
    StringBuilder sb = {0};
    sb_init(&sb, arena);
    sb_append_cstr(&sb, "declare void @init()\n");
    back_end_append_core_lifecycle_declarations(&sb, core_lifecycle);
    if (main_info.takes_args) {
        sb_append_cstr(&sb, "declare i64 @strlen(ptr)\n");
    }
    sb_append_cstr(&sb, "declare ");
    back_end_append_main_return_type(&sb, main_info);
    sb_append_cstr(&sb, " @$main(");
    if (main_info.takes_args) {
        sb_append_cstr(&sb, "{ ptr, i64 }");
    }
    sb_append_cstr(
        &sb,
        ")\n"
        "\n"
#if OS_WINDOWS
        "declare ptr @nrt_windows_utf8_argv(i32, ptr)\n"
        "declare void @nrt_windows_free_argv(i32, ptr)\n"
        "define i32 @wmain(i32 %argc, ptr %wide_argv) {\n"
        "entry:\n"
        "  %argv = call ptr @nrt_windows_utf8_argv(i32 %argc, ptr %wide_argv)\n"
#else
        "define i32 @main(i32 %argc, ptr %argv) {\n"
        "entry:\n"
#endif
        "  %argc64 = sext i32 %argc to i64\n"
        "  call void @init()\n");
    back_end_append_core_lifecycle_call(&sb, core_lifecycle, true);
    back_end_append_main_call(&sb, main_info);
    back_end_append_core_lifecycle_call(&sb, core_lifecycle, false);
#if OS_WINDOWS
    sb_append_cstr(
        &sb, "  call void @nrt_windows_free_argv(i32 %argc, ptr %argv)\n");
#endif
    if (main_info.returns_void) {
        sb_append_cstr(&sb, "  ret i32 0\n}\n");
    } else {
        sb_append_cstr(&sb, "  ret i32 %result\n}\n");
    }
    return sb_to_string(&sb);
}

internal string
back_end_llvm_runtime_windowed_epilogue(Arena*                   arena,
                                        BackEndRootMainInfo      main_info,
                                        BackEndCoreLifecycleInfo core_lifecycle)
{
    StringBuilder sb = {0};
    sb_init(&sb, arena);
    sb_append_cstr(
        &sb, "declare void @init()\ndeclare void @nrt_windows_init_stdio()\n");
    back_end_append_core_lifecycle_declarations(&sb, core_lifecycle);
    if (main_info.takes_args) {
        sb_append_cstr(&sb, "declare i64 @strlen(ptr)\n");
    }
    sb_append_cstr(&sb, "declare ");
    back_end_append_main_return_type(&sb, main_info);
    sb_append_cstr(&sb, " @$main(");
    if (main_info.takes_args) {
        sb_append_cstr(&sb, "{ ptr, i64 }");
    }
    sb_append_cstr(&sb,
                   ")\n"
                   "\n"
                   "define i32 @WinMain(ptr %hInstance, ptr %hPrevInstance, "
                   "ptr %lpCmdLine, i32 %nCmdShow) {\n"
                   "entry:\n"
                   "  %argc64 = add i64 0, 0\n"
                   "  %argv = inttoptr i64 0 to ptr\n"
                   "  call void @nrt_windows_init_stdio()\n"
                   "  call void @init()\n");
    back_end_append_core_lifecycle_call(&sb, core_lifecycle, true);
    back_end_append_main_call(&sb, main_info);
    back_end_append_core_lifecycle_call(&sb, core_lifecycle, false);
    if (main_info.returns_void) {
        sb_append_cstr(&sb, "  ret i32 0\n}\n");
    } else {
        sb_append_cstr(&sb, "  ret i32 %result\n}\n");
    }
    return sb_to_string(&sb);
}

string back_end_llvm_runtime_epilogue(Arena*                   arena,
                                      BackEndRootMainInfo      main_info,
                                      BackEndCoreLifecycleInfo core_lifecycle,
                                      bool                     windowed)
{
    if (windowed) {
        return back_end_llvm_runtime_windowed_epilogue(
            arena, main_info, core_lifecycle);
    }
    return back_end_llvm_runtime_console_epilogue(
        arena, main_info, core_lifecycle);
}

string back_end_llvm_runtime_render_init(Arena* arena,
                                         Array(u32) init_module_indices)
{
    StringBuilder init_ll_builder = {0};
    sb_init(&init_ll_builder, arena);
    for (u32 i = 0; i < array_count(init_module_indices); ++i) {
        sb_format(&init_ll_builder,
                  "declare void @m%u.init()\n",
                  init_module_indices[i]);
    }
    if (array_count(init_module_indices) > 0) {
        sb_append_char(&init_ll_builder, '\n');
    }
    sb_append_cstr(&init_ll_builder, "define void @init() {\n");
    for (u32 i = 0; i < array_count(init_module_indices); ++i) {
        sb_format(&init_ll_builder,
                  "  call void @m%u.init()\n",
                  init_module_indices[i]);
    }
    sb_append_cstr(&init_ll_builder, "  ret void\n}\n");
    return sb_to_string(&init_ll_builder);
}

//------------------------------------------------------------------------------
