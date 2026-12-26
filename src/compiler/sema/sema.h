//------------------------------------------------------------------------------
// Semantic analysis module
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#pragma once

#include <compiler/ast/ast.h>
#include <compiler/compiler.h>

//------------------------------------------------------------------------------

typedef enum : u8 {
    SK_Constant,
    SK_Variable,
    SK_TypeAlias,
    SK_Function,
    SK_FfiFunction,
    SK_Module,
    SK_BuiltinFunction,
    SK_GenericTypeAlias,
    SK_GenericFunction,
    SK_CompoundFunction,
    SK_Trait,
} SemaDeclKind;

typedef enum : u8 {
    STK_Void,
    STK_UntypedInteger,
    STK_UntypedFloat,
    STK_Nil,
    STK_String,
    STK_Bool,
    STK_I8,
    STK_I16,
    STK_I32,
    STK_I64,
    STK_U8,
    STK_U16,
    STK_U32,
    STK_U64,
    STK_F32,
    STK_F64,
    STK_Isize,
    STK_Usize,
    STK_Arena,
    STK_VaList,
    STK_Function,
    STK_Module,
    STK_Tuple,
    STK_Array,
    STK_Slice,
    STK_DynamicArray,
    STK_Box,
    STK_Atomic,
    STK_Pointer,
    STK_Plex,
    STK_Union,
    STK_Enum,
    STK_Never,
} SemaTypeKind;

//------------------------------------------------------------------------------
// One semantic type row stored outside the AST.

typedef struct {
    SemaTypeKind kind;
    u16          param_count;
    u16          flags;
    u32          first_param_type;
    u32          return_type;
    u32          first_plex_use;
    u16          plex_use_count;
} SemaType;

typedef enum : u16 {
    STF_None            = 0,
    STF_PlexC           = 1 << 0,
    STF_PlexPacked      = 1 << 1,
    STF_FunctionVarargs = 1 << 2,
    STF_Optional        = 1 << 3,
    STF_Result          = 1 << 4,
    STF_PlexEmbedded    = 1 << 5,
    STF_FunctionCVaList = 1 << 6,
    STF_RuntimeArray    = 1 << 7,
    // A `cstr`: laid out and operated on exactly like `^i8`, but a distinct
    // type so that only NUL-terminated text displays as text.
    STF_CString         = 1 << 8,
} SemaTypeFlag;

typedef struct {
    u32 type_index;
    u32 first_field;
    u32 field_count;
} SemaPlexUse;

typedef struct {
    const u32* param_symbols;
    const u32* arg_types;
    u32        count;
} SemaTypeSubstitution;

//------------------------------------------------------------------------------
// A top-level declaration collected from an AK_Bind node.

typedef struct {
    SemaDeclKind kind;
    u32          symbol_handle;
    u32          bind_node_index;
    u32          type_node_index;
    u32          value_node_index;
    u32          type_index;
    u32          import_module_index;
    u32          import_decl_index;
} SemaDecl;

typedef enum : u8 {
    SLK_Param,
    SLK_Variable,
    SLK_Binder,
    SLK_Constant,
    SLK_Function,
    SLK_TypeAlias,
} SemaLocalKind;

typedef struct {
    SemaLocalKind kind;
    bool          implicit;
    bool          is_variadic;
    bool          synthetic;
    u32           symbol_handle;
    u32           owner_decl_index;
    u32           scope_index;
    u32           decl_node_index;
    u32           decl_token_index;
    u32           type_node_index;
    u32           value_node_index;
    u32           type_index;
    u32           lowered_symbol_handle;
} SemaLocal;

typedef struct {
    u32  owner_decl_index;
    u32  parent_scope_index;
    u32  first_local;
    u32  local_count;
    bool locals_collected;
} SemaScope;

typedef enum : u8 {
    SAO_None,
    SAO_Load,
    SAO_Store,
    SAO_Exchange,
    SAO_FetchAdd,
    SAO_FetchSub,
    SAO_FetchAnd,
    SAO_FetchOr,
    SAO_FetchXor,
    SAO_CompareExchange,
    SAO_CompareExchangeWeak,
} SemaAtomicOp;

typedef struct {
    u32          symbol_handle;
    u32          decl_index;
    u32          impl_node_index;
    u32          target_type_node_index;
    u32          generic_params_index;
    bool         is_public;
    bool         is_associated;
    bool         first_param_is_receiver;
    bool         returns_self;
    bool         is_trait_impl;
    SemaAtomicOp atomic_op;
} SemaMethod;

//------------------------------------------------------------------------------
// A dependency edge between two top-level declarations.

typedef struct {
    u32 from_decl_index;
    u32 to_decl_index;
} SemaDeclDep;

typedef struct {
    u32 decl_index;
    u32 symbol_handle;
    u32 type_index;
} SemaIteratorCall;

typedef struct {
    u32 symbol_handle;
    u32 template_decl_index;
    u32 fn_node_index;
    u32 root_scope_index;
    u32 type_index;
    u32 first_arg_type;
    u32 arg_count;
    Array(u32) node_decl_indices;
    Array(u32) node_local_indices;
    Array(u32) node_scope_indices;
    Array(u32) node_lowered_symbol_handles;
    Array(u32) node_compound_selected_decl_indices;
    Array(u32) node_type_indices;
    Array(u32) node_method_call_decl_indices;
    Array(bool) node_method_call_receiver_refs;
    Array(bool) node_method_call_receiver_derefs;
    Array(bool) node_method_call_explicit_traits;
    Array(u32) on_branch_local_indices;
    Array(u32) on_branch_scope_indices;
    Array(u32) pattern_local_indices;
    Array(u32) pattern_type_indices;
} SemaGenericFnInstantiation;

typedef struct {
    u32 symbol_handle;
    u32 type_index;
    i64 value;
} SemaCompileTimeValue;

typedef struct {
    u32 symbol_handle;
    u32 template_decl_index;
    u32 fn_node_index;
    u32 type_index;
    u32 first_value;
    u32 value_count;
} SemaCompileTimeFnInstantiation;

typedef enum : u8 {
    SCS_Unresolved,
    SCS_Resolving,
    SCS_Resolved,
} SemaCompoundState;

// One flattened compound declaration. Candidate rows are concrete function
// declaration indices in the owning semantic table.
typedef struct {
    u32               decl_index;
    u32               node_index;
    u32               first_candidate;
    u32               candidate_count;
    SemaCompoundState state;
} SemaCompoundFunction;

//------------------------------------------------------------------------------
// Custom element equality selected during semantic checking. Built-in
// collection comparisons borrow their elements when calling these methods.
typedef struct {
    u32 type_index;
    u32 decl_index;
} SemaEqualityMethod;

// Source-to-destination record mappings also break pointer cycles during
// import. Opaque declarations keep a self-mapping to retain their origin when
// an analysis result is moved into the final program.
typedef struct {
    const void* source;
    u32         source_type;
    u32         destination_type;
    u32         name_symbol; // Destination lexer; diagnostic metadata only.
    bool        complete;
} SemaImportedRecord;

// Compact semantic side tables keyed by declaration and AST node index.

typedef struct {
    const ProgramInfo* program;
    bool main_status_wrapper; // Validated optional/result entry point.
    u32  current_module_index;
    Array(SemaType) types;
    Array(SemaImportedRecord) imported_records;
    Array(u32) type_param_types;
    Array(u32) type_param_symbols;
    Array(i64) type_param_values;
    Array(bool) type_param_braced_payloads;
    Array(bool) type_param_explicit_discriminants;
    Array(u8) type_param_bit_widths;
    Array(u8) type_param_bit_offsets;
    Array(bool) type_param_bit_starts;
    Array(u32) type_param_bit_storage_types;
    Array(SemaPlexUse) plex_uses;
    Array(SemaDecl) decls;
    Array(SemaGenericFnInstantiation) generic_fn_instantiations;
    Array(SemaCompileTimeFnInstantiation) compile_time_fn_instantiations;
    Array(SemaCompileTimeValue) compile_time_values;
    Array(SemaCompoundFunction) compound_functions;
    Array(u32) compound_candidates;
    Array(SemaMethod) methods;
    Array(SemaIteratorCall) iterator_calls;
    Array(SemaEqualityMethod) equality_methods;
    Array(SemaLocal) locals;
    Array(SemaScope) scopes;
    Array(SemaDeclDep) deps;
    Array(u32) ordered_decl_indices;
    Array(u32) node_decl_indices;
    Array(u32) node_local_indices;
    Array(u32) node_scope_indices;
    Array(u32) node_lowered_symbol_handles;
    Array(u32) node_type_indices;
    Array(u32) node_method_call_decl_indices;
    Array(u32) node_compound_selected_decl_indices;
    Array(bool) node_method_call_receiver_refs;
    Array(bool) node_method_call_receiver_derefs;
    Array(bool) node_method_call_explicit_traits;
    Array(u32) node_implicit_array_type_indices;
    Array(u32) on_branch_local_indices;
    Array(u32) on_branch_scope_indices;
    Array(u32) pattern_local_indices;
    Array(u32) pattern_type_indices;
    Array(bool) node_is_type_expr;
    Array(bool) node_const_known;
    Array(i64) node_const_values;
    bool expression_block_hint_active;
    u32  expression_block_hint_node;
    u32  expression_block_hint_type;
    bool bitfield_mismatch_context_active;
    u32  bitfield_mismatch_value_node_index;
    u32  bitfield_mismatch_symbol;
    u32  bitfield_mismatch_type;
    bool recoverable_method_call_error;
    bool inferring_expression_function_return;
    u32  inferred_expression_propagation_type;
} Sema;

//------------------------------------------------------------------------------

bool sema_analyse(const Lexer*           lexer,
                  Ast*                   ast,
                  const FrontEndOptions* options,
                  Sema*                  out_sema);
void sema_done(Sema* sema);

u32 sema_import_symbol_handle(Lexer*       dst_lexer,
                              const Lexer* src_lexer,
                              u32          src_symbol_handle);
u32 sema_import_type(Lexer*       dst_lexer,
                     Sema*        dst_sema,
                     const Lexer* src_lexer,
                     const Sema*  src_sema,
                     u32          src_type_index);

u32  sema_no_decl(void);
u32  sema_no_local(void);
u32  sema_no_type(void);
u32  sema_materialise_type(const Sema* sema, u32 type_index);
// Existing storage; false for values that need an anonymous stack copy.
bool sema_node_is_addressable(const Ast* ast, const Sema* sema, u32 node_index);
bool sema_explicit_enum_integer(const Lexer* lexer,
                                const Ast*   ast,
                                Sema*        sema,
                                u32          node_index,
                                i64*         out_value);
// A unique use path exposes its first embedded subobject. Counts saturate at 2.
typedef struct {
    u32 path_count;
    u32 first_field;
    u32 type_index;
} SemaPlexEmbedding;
SemaPlexEmbedding sema_plex_embedding(const Sema* sema, u32 source, u32 target);

bool   sema_type_is_integer(const Sema* sema, u32 type_index);
bool   sema_type_is_concrete_integer(const Sema* sema, u32 type_index);
bool   sema_type_is_float(const Sema* sema, u32 type_index);
string sema_type_name(const Lexer* lexer,
                      const Sema*  sema,
                      Arena*       arena,
                      u32          type_index);
bool   sema_bind_generic_type_node(const Lexer*            lexer,
                                   const Ast*              ast,
                                   Sema*                   sema,
                                   const AstGenericParams* generic,
                                   u32                     type_node_index,
                                   u32                     actual_type,
                                   Array(u32) arg_types);

//------------------------------------------------------------------------------

// Types formatted directly by the runtime and canonical Display.show.
bool sema_type_is_builtin_interpolatable(const Sema* sema, u32 type_index);

// Checked range assignment: element-compatible values fill; slices copy.
bool sema_range_assignment_is_copy(const Sema* sema, u32 target, u32 value);
u32  sema_cast_count_node(const Ast* ast, const Sema* sema, u32 node_index);

// Physical anonymous/use group containing a promoted logical field, if any.
const SemaPlexUse*
sema_record_field_group(const Sema* sema, u32 type_index, u32 field_index);
