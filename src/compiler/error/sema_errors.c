//------------------------------------------------------------------------------
// Semantic analysis errors
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#include <compiler/error/error.h>

//------------------------------------------------------------------------------
// Report use of a symbol that has no matching top-level binding.

bool error_0300_unknown_symbol(NerdSource source, ErrorSpan span, string symbol)
{
    return error_0300_unknown_symbol_with_private_modules(
        source, span, symbol, NULL, 0);
}

internal void error_add_private_module_help(ErrorInfo*    error,
                                            string        symbol,
                                            const string* modules,
                                            u32           count)
{
    for (u32 i = 0; i < count; ++i) {
        error_add_help(error,
                       "Used module `" STRINGP "` declares `" STRINGP
                       "` privately. "
                       "Did you intend to mark that declaration `pub`?",
                       STRINGV(modules[i]),
                       STRINGV(symbol));
    }
}

bool error_0300_unknown_symbol_with_private_modules(NerdSource    source,
                                                    ErrorSpan     span,
                                                    string        symbol,
                                                    const string* modules,
                                                    u32           module_count)
{
    ErrorInfo error = error_init(
        source, span, "Unknown symbol `" STRINGP "`", STRINGV(symbol));
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This symbol is not defined");
    error_add_help(&error,
                   "Add a binding for `" STRINGP "` or fix the spelling.",
                   STRINGV(symbol));
    error_add_private_module_help(&error, symbol, modules, module_count);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a repeated top-level binding for the same symbol.

bool error_0301_duplicate_binding(NerdSource source,
                                  ErrorSpan  span,
                                  string     symbol,
                                  ErrorSpan  previous_span)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Duplicate binding for symbol `" STRINGP "`",
                                 STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This binding redefines `" STRINGP "`",
                        STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        previous_span,
                        "Previous binding of `" STRINGP "` is here",
                        STRINGV(symbol));
    error_add_help(
        &error,
        "Rename one of the bindings or remove the duplicate definition.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a dependency cycle between top-level bindings.

bool error_0302_dependency_cycle(NerdSource source,
                                 ErrorSpan  span,
                                 string     symbol,
                                 ErrorSpan  dependency_span,
                                 string     dependency_symbol)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Dependency cycle involving `" STRINGP "`",
                                 STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This binding participates in a dependency cycle");
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        dependency_span,
                        "Cycle closes through `" STRINGP "` here",
                        STRINGV(dependency_symbol));
    error_add_help(&error,
                   "Break the cycle by rewriting one of the bindings so it no "
                   "longer depends on the other.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a type annotation that names an unsupported type.

bool error_0303_unknown_type(NerdSource source,
                             ErrorSpan  span,
                             string     type_name)
{
    return error_0303_unknown_type_with_private_modules(
        source, span, type_name, NULL, 0);
}

bool error_0303_unknown_type_with_private_modules(NerdSource    source,
                                                  ErrorSpan     span,
                                                  string        type_name,
                                                  const string* modules,
                                                  u32           module_count)
{
    ErrorInfo error = error_init(
        source, span, "Unknown type `" STRINGP "`", STRINGV(type_name));
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This type name is not defined");
    error_add_help(&error,
                   "Use a defined type name, or one of the built-in primitive "
                   "types.");
    error_add_private_module_help(&error, type_name, modules, module_count);
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a semantic type mismatch.

bool error_0304_type_mismatch_with_help(NerdSource source,
                                        ErrorSpan  span,
                                        string     expected_type,
                                        string     actual_type,
                                        string     help)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Type mismatch: expected `" STRINGP "`, found `" STRINGP "`",
                   STRINGV(expected_type),
                   STRINGV(actual_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This expression has type `" STRINGP "`",
                        STRINGV(actual_type));
    error_add_help(&error, STRINGP, STRINGV(help));
    error_add_type_definitions(&error, expected_type);
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

bool error_0370_arena_copy(NerdSource source, ErrorSpan span)
{
    ErrorInfo error =
        error_init(source, span, "Arena storage cannot be copied");
    error_add_reference(
        &error,
        ERROR_REF_PRIMARY,
        span,
        "This expression would copy an arena or an aggregate containing one");
    error_add_help(&error,
                   "Use `^arena` to share an existing arena, or construct a "
                   "fresh arena value.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a variable initialised from a call to a function that returns no
// value.  The function's signature is shown as a second snippet so the missing
// `-> Type` is visible without opening the other file.

bool error_0371_variable_from_void_call(NerdSource source,
                                        ErrorSpan  variable_span,
                                        ErrorSpan  call_span,
                                        string     variable,
                                        string     callee,
                                        NerdSource definition_source,
                                        ErrorSpan  definition_span,
                                        ErrorSpan  definition_extent)
{
    ErrorInfo error = error_init(
        source, call_span, "`" STRINGP "` returns no value", STRINGV(callee));
    error_add_reference(
        &error, ERROR_REF_PRIMARY, call_span, "This call produces no value");
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        variable_span,
                        "`" STRINGP "` needs a value to store",
                        STRINGV(variable));
    if (definition_span.end > definition_span.start) {
        error_add_definition(&error,
                             definition_source,
                             definition_span,
                             definition_extent,
                             "`" STRINGP "` is defined here",
                             STRINGV(callee));
    }
    error_add_note(&error,
                   "Functions written without `-> Type` return no value.");
    error_add_help(&error,
                   "Add `-> Type` to the declaration of `" STRINGP
                   "` if it returns something, or call it as a statement "
                   "without assigning it to `" STRINGP "`.",
                   STRINGV(callee),
                   STRINGV(variable));
    error_render(&error);
    return false;
}

bool error_0304_type_mismatch(NerdSource source,
                              ErrorSpan  span,
                              string     expected_type,
                              string     actual_type)
{
    // A `^i8` is never implicitly a `cstr`, because that would claim NUL
    // termination; point at the explicit conversion instead.
    if (string_eq(expected_type, s("cstr")) &&
        string_eq(actual_type, s("^i8"))) {
        return error_0304_type_mismatch_with_help(
            source,
            span,
            expected_type,
            actual_type,
            s("If the bytes are NUL-terminated, convert explicitly with "
              "`.as(cstr)`."));
    }
    return error_0304_type_mismatch_with_help(
        source,
        span,
        expected_type,
        actual_type,
        s("Change the expression or annotation so both sides use the same "
          "type."));
}

// A generic operator needs an explicit contract, even before instantiation.
bool error_0304_missing_trait_constraint(NerdSource source,
                                         ErrorSpan  span,
                                         string     param,
                                         string     trait)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Generic parameter `" STRINGP
                                 "` requires an `" STRINGP "` constraint",
                                 STRINGV(param),
                                 STRINGV(trait));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This operation requires `" STRINGP ": " STRINGP "`",
                        STRINGV(param),
                        STRINGV(trait));
    error_add_help(&error,
                   "Add `where " STRINGP ": " STRINGP
                   "` to the generic function or impl.",
                   STRINGV(param),
                   STRINGV(trait));
    error_add_type_definitions(&error, trait);
    error_render(&error);
    return false;
}

bool error_0304_type_mismatch_with_note(NerdSource source,
                                        ErrorSpan  span,
                                        string     expected_type,
                                        string     actual_type,
                                        cstr       note_format,
                                        ...)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Type mismatch: expected `" STRINGP "`, found `" STRINGP "`",
                   STRINGV(expected_type),
                   STRINGV(actual_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This expression has type `" STRINGP "`",
                        STRINGV(actual_type));
    va_list args;
    va_start(args, note_format);
    error_add_notev(&error, note_format, args);
    va_end(args);
    error_add_help(&error,
                   "Change the expression or annotation so both sides use the "
                   "same type.");
    error_add_type_definitions(&error, expected_type);
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

bool error_0304_integer_used_as_pointer(NerdSource source,
                                        ErrorSpan  span,
                                        string     expected_type,
                                        string     actual_type)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Type mismatch: expected `" STRINGP "`, found `" STRINGP "`",
                   STRINGV(expected_type),
                   STRINGV(actual_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This integer cannot be used directly as a pointer");
    error_add_help(&error,
                   "Use `nil` for a null pointer, or use `.as(^T)` when an "
                   "integer address is intentional.");
    error_add_type_definitions(&error, expected_type);
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

bool error_0304_missing_plex_pattern_fields(NerdSource source,
                                            ErrorSpan  span,
                                            string     missing_fields)
{
    ErrorInfo error =
        error_init(source, span, "Plex pattern is missing fields");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This pattern does not mention every field");
    error_add_note(&error, "Missing fields: " STRINGP, STRINGV(missing_fields));
    error_add_help(
        &error,
        "Match or bind each field, use `field: _` to ignore a field, "
        "or add trailing `...` to ignore all remaining fields.");
    error_render(&error);
    return false;
}

bool error_0304_missing_plex_fields(NerdSource source,
                                    ErrorSpan  span,
                                    string     missing_fields,
                                    u32        missing_field_count)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Plex literal is missing required field%s",
                                 missing_field_count == 1 ? "" : "s");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This literal does not initialise every required "
                        "field");
    error_add_note(&error,
                   "Missing field%s: " STRINGP,
                   missing_field_count == 1 ? "" : "s",
                   STRINGV(missing_fields));
    error_add_help(&error,
                   "Add all fields required by the plex type, or write `...` "
                   "in the literal to initialise omitted fields with their "
                   "default values.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a field in a plex or union literal that the target type does not own.

bool error_0304_unknown_record_literal_field(NerdSource source,
                                             ErrorSpan  span,
                                             string     record_kind,
                                             string     expected_type,
                                             string     field_name,
                                             string     suggested_field_name)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Unknown field `" STRINGP "` in " STRINGP
                                 " literal of type `" STRINGP "`",
                                 STRINGV(field_name),
                                 STRINGV(record_kind),
                                 STRINGV(expected_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "The target " STRINGP
                        " type has no field named `" STRINGP "`",
                        STRINGV(record_kind),
                        STRINGV(field_name));
    if (suggested_field_name.count > 0) {
        error_add_help(&error,
                       "Did you mean `" STRINGP "`?",
                       STRINGV(suggested_field_name));
    } else {
        error_add_help(&error,
                       "Use a field declared by the target " STRINGP " type.",
                       STRINGV(record_kind));
    }
    error_add_type_definitions(&error, expected_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report tuple-style enum pattern syntax used for a braced enum payload.

bool error_0304_enum_payload_pattern_field_names(NerdSource source,
                                                 ErrorSpan  span,
                                                 string     variant_name)
{
    ErrorInfo error =
        error_init(source, span, "Enum payload pattern is missing field names");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This variant has a braced payload with named fields");
    error_add_help(&error,
                   "Name the fields in the pattern, for example `" STRINGP
                   " { field: binding }`. If the binding name is the same as "
                   "the field name, `" STRINGP " { field }` is shorthand.",
                   STRINGV(variant_name),
                   STRINGV(variant_name));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report call syntax used to construct an enum variant with a braced payload.

bool error_0304_enum_payload_constructor_field_names(NerdSource source,
                                                     ErrorSpan  span,
                                                     string     variant_name)
{
    ErrorInfo error = error_init(
        source, span, "Enum variant with named fields requires braced syntax");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This variant has a braced payload with named fields");
    error_add_help(&error,
                   "Construct it as `" STRINGP
                   " { field: value }` instead of calling it with `(...)`.",
                   STRINGV(variant_name));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a named field pattern that does not match the plex payload fields.

bool error_0304_unknown_plex_pattern_field(NerdSource source,
                                           ErrorSpan  span,
                                           string     field_name,
                                           string     suggested_field_name)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Unknown field `" STRINGP "` in plex pattern",
                                 STRINGV(field_name));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "No field named `" STRINGP
                        "` exists on the matched plex type",
                        STRINGV(field_name));
    if (suggested_field_name.count > 0) {
        error_add_help(&error,
                       "Write `" STRINGP ": " STRINGP
                       "` to bind field `" STRINGP "` to local `" STRINGP
                       "`. Pattern shorthand only works when the field and "
                       "binding have the same name.",
                       STRINGV(suggested_field_name),
                       STRINGV(field_name),
                       STRINGV(suggested_field_name),
                       STRINGV(field_name));
    } else {
        error_add_help(
            &error,
            "If you meant to bind an existing field to a differently "
            "named local, write `field: binding`. Pattern shorthand "
            "only works when the field and binding have the same "
            "name.");
    }
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report assignment to a non-variable symbol.

bool error_0305_invalid_assignment_target(NerdSource source,
                                          ErrorSpan  span,
                                          string     symbol)
{
    ErrorInfo error = error_init(
        source, span, "Cannot assign to `" STRINGP "`", STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP "` is not a mutable variable",
                        STRINGV(symbol));
    error_add_help(&error,
                   "Declare `" STRINGP
                   "` as a variable with `:` or assign to a "
                   "different mutable symbol.",
                   STRINGV(symbol));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a variable declaration using an unsupported storage type.

bool error_0306_invalid_variable_type(NerdSource source,
                                      ErrorSpan  span,
                                      string     type_name)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Invalid variable type `" STRINGP "`",
                                 STRINGV(type_name));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "Variables cannot hold values of this type");
    error_add_help(&error,
                   "Give the variable a concrete storage type such as a "
                   "number, `bool`, `string`, pointer, array, slice, "
                   "tuple, optional, or user-defined type.");
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an explicit cast between incompatible types.

bool error_0307_invalid_counted_cast(NerdSource source,
                                     ErrorSpan  span,
                                     string     target_type,
                                     string     help)
{
    ErrorInfo error = error_init(
        source,
        span,
        "A pointer cast with a count requires a slice type, not `" STRINGP "`",
        STRINGV(target_type));
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "Expected a slice type here");
    error_add_help(&error, STRINGP, STRINGV(help));
    error_render(&error);
    return false;
}

bool error_0307_invalid_cast(NerdSource source,
                             ErrorSpan  span,
                             string     source_type,
                             string     target_type)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Cannot cast `" STRINGP "` to `" STRINGP "`",
                                 STRINGV(source_type),
                                 STRINGV(target_type));
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This cast is not supported");
    error_add_help(&error,
                   "Use explicit casts only between compatible primitive "
                   "types.");
    error_add_type_definitions(&error, source_type);
    error_add_type_definitions(&error, target_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report use of a type name in a value position.

bool error_0308_type_used_as_value(NerdSource source,
                                   ErrorSpan  span,
                                   string     type_name)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Cannot use type `" STRINGP "` as a value",
                                 STRINGV(type_name));
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This name refers to a type");
    error_add_help(&error,
                   "Use `" STRINGP "` in a type annotation or bind a runtime "
                   "value instead.",
                   STRINGV(type_name));
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a dependency cycle between type aliases.

bool error_0309_type_alias_cycle(NerdSource source,
                                 ErrorSpan  span,
                                 string     symbol,
                                 ErrorSpan  dependency_span,
                                 string     dependency_symbol)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Type alias cycle involving `" STRINGP "`",
                                 STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This alias participates in a type cycle");
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        dependency_span,
                        "Cycle closes through `" STRINGP "` here",
                        STRINGV(dependency_symbol));
    error_add_help(&error,
                   "Break the cycle by rewriting one of the aliases so it "
                   "resolves to a concrete type.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report use of runtime interpolation outside a runtime context.

bool error_0310_invalid_interpolation_context(NerdSource source, ErrorSpan span)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Runtime interpolated strings cannot be top-level values");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This interpolation needs runtime string building");
    error_add_help(&error,
                   "Use only compile-time values in top-level interpolated "
                   "strings, or move the interpolation into a function.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report interpolation of an unsupported semantic type.

bool error_0311_invalid_interpolation_type(NerdSource source,
                                           ErrorSpan  span,
                                           string     type_name)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Cannot interpolate values of type `" STRINGP "`",
                   STRINGV(type_name));
    error_add_reference(
        &error,
        ERROR_REF_PRIMARY,
        span,
        "This expression type cannot be converted to string yet");
    error_add_help(&error,
                   "Use a built-in primitive or `string`, or cast the value "
                   "to a supported type first.");
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a function call with the wrong number of arguments.

bool error_0313_argument_count_mismatch(NerdSource source,
                                        ErrorSpan  span,
                                        u32        expected_count,
                                        u32        actual_count)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Argument count mismatch: expected %u, found %u",
                   expected_count,
                   actual_count);
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This call uses the wrong arity");
    error_add_help(&error,
                   "Pass exactly %u argument%s to match the function "
                   "signature.",
                   expected_count,
                   expected_count == 1 ? "" : "s");
    error_render(&error);
    return false;
}

bool error_0313_argument_count_mismatch_with_params(
    NerdSource    source,
    ErrorSpan     span,
    u32           expected_count,
    u32           actual_count,
    const string* missing_params,
    u32           missing_param_count)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Argument count mismatch: expected %u, found %u",
                   expected_count,
                   actual_count);
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This call uses the wrong arity");
    for (u32 i = 0; i < missing_param_count; ++i) {
        error_add_help(&error,
                       "Pass an argument for parameter `" STRINGP "`.",
                       STRINGV(missing_params[i]));
    }
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a block-bodied function with an explicit return type that falls
// through without returning a value.

bool error_0314_missing_return(NerdSource source,
                               ErrorSpan  span,
                               string     return_type)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Missing return for function returning `" STRINGP "`",
                   STRINGV(return_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This function can reach the end without returning a "
                        "`" STRINGP "` value",
                        STRINGV(return_type));
    error_add_note(&error,
                   "Block-bodied functions with explicit return types must "
                   "return a value before they end.");
    error_add_help(&error,
                   "Add `return <expr>` to the function body or remove the "
                   "explicit return type if the function should not produce a "
                   "value.");
    error_add_type_definitions(&error, return_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a program with no valid `main` entry point.

bool error_0315_missing_entry_point(NerdSource source, ErrorSpan span)
{
    ErrorInfo error = error_init(source, span, "Missing entry point `main`");
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "No `main` function is defined");
    error_add_note(&error, "Programs currently require a `main` entry point.");
    error_add_help(
        &error,
        "Add `main :: fn () => 0`, `main :: fn (args: []string) => 0`, or "
        "another supported function bound to main returning an integer, no "
        "value, `?void`, `?i32`, or a result with `void`/`i32` success.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a `main` binding that does not have the required entry-point type.

bool error_0316_invalid_entry_point(NerdSource source,
                                    ErrorSpan  span,
                                    string     actual_type)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Invalid type for entry point `main`: found `" STRINGP "`",
                   STRINGV(actual_type));
    error_add_reference(
        &error,
        ERROR_REF_PRIMARY,
        span,
        "`main` must be a function with no parameters or one `[]string` "
        "parameter, returning an integer, no value, `?void`, `?i32`, or a "
        "result with `void`/`i32` success");
    error_add_help(&error,
                   "Change `main` to `fn ()`, or to `fn (args: []string)` if "
                   "the program needs command-line arguments.");
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a nested function trying to capture an enclosing local binding.

bool error_0317_non_closure_capture(NerdSource source,
                                    ErrorSpan  span,
                                    string     symbol)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Cannot capture outer binding `" STRINGP "`",
                                 STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "Nested functions are non-closures, so `" STRINGP
                        "` is not available here",
                        STRINGV(symbol));
    error_add_help(&error,
                   "Pass `" STRINGP
                   "` as a parameter instead of referencing it from the "
                   "enclosing function scope.",
                   STRINGV(symbol));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report use of an explicit return type together with a fat-arrow body.

bool error_0318_mixed_function_return_style(NerdSource source, ErrorSpan span)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Cannot combine an explicit return type with "
                                 "a fat-arrow body");
    error_add_reference(
        &error,
        ERROR_REF_PRIMARY,
        span,
        "This function uses `->` for an explicit return type and `=>` for an "
        "expression body");
    error_add_note(&error,
                   "Fat-arrow functions infer their return type from the body "
                   "expression.");
    error_add_help(&error,
                   "Use `fn (...) => expr` for inferred returns, or rewrite "
                   "the function as `fn (...) -> T { return expr }`.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Rendered pointer type names start with `^`; condition errors use this to
// suggest an explicit `nil` comparison.

internal bool error_type_is_pointer(string type_name)
{
    return type_name.count > 0 && type_name.data[0] == '^';
}

//------------------------------------------------------------------------------
// Report a non-boolean condition in an `on` expression.

bool error_0319_invalid_on_condition(NerdSource source,
                                     ErrorSpan  span,
                                     string     actual_type)
{
    ErrorInfo error = error_init(
        source,
        span,
        "`on` condition requires bool, box, optional or result, found "
        "`" STRINGP "`",
        STRINGV(actual_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This expression cannot be used as a condition");
    if (error_type_is_pointer(actual_type)) {
        error_add_help(&error,
                       "Pointers have no truthiness; compare with `nil`, as "
                       "in `pointer != nil`.");
    } else {
        error_add_help(&error,
                       "Use bool or box/optional/result presence, or "
                       "block-form `on` for value matching.");
    }
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a failed top-level platform assertion.

bool error_0336_platform_assertion_failed(NerdSource source,
                                          ErrorSpan  span,
                                          string     key,
                                          bool       is_negated)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Platform assertion failed for `" STRINGP "`",
                                 STRINGV(key));
    error_add_reference(
        &error,
        ERROR_REF_PRIMARY,
        span,
        is_negated ? "This file requires the platform key to be disabled"
                   : "This file requires the platform key to be enabled");
    if (is_negated) {
        error_add_help(&error,
                       "Build without this platform key, or remove the negated "
                       "assertion.");
    } else {
        error_add_help(&error,
                       "Build for a matching platform, build mode, or define "
                       "the key with `-D" STRINGP "`.",
                       STRINGV(key));
    }
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report mismatched branch result types in an `on` expression.

bool error_0320_on_branch_type_mismatch(NerdSource source,
                                        ErrorSpan  true_span,
                                        string     true_type,
                                        ErrorSpan  false_span,
                                        string     false_type)
{
    ErrorInfo error = error_init(
        source, false_span, "`on` branches must return the same type");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        false_span,
                        "This branch has type `" STRINGP "`",
                        STRINGV(false_type));
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        true_span,
                        "The other branch has type `" STRINGP "`",
                        STRINGV(true_type));
    error_add_help(&error, "Make both branches produce exactly the same type.");
    error_add_type_definitions(&error, true_type);
    error_add_type_definitions(&error, false_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report value-form `on` over an unsupported scrutinee type.

bool error_0321_invalid_on_match_type(NerdSource source,
                                      ErrorSpan  span,
                                      string     actual_type)
{
    ErrorInfo error = error_init(
        source,
        span,
        "Block-form `on` does not support values of type `" STRINGP "`",
        STRINGV(actual_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This matched value type is unsupported");
    error_add_help(&error,
                   "Block-form `on` supports `bool` and `string` scrutinees, "
                   "plus concrete integer scrutinees.");
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a top-level wildcard in a value-form `on` branch.

bool error_0322_invalid_on_wildcard_pattern(NerdSource source, ErrorSpan span)
{
    ErrorInfo error = error_init(
        source, span, "Block-form `on` wildcard pattern must use `else`");
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This wildcard matches every value");
    error_add_help(&error,
                   "Use an `else` branch instead of `_` as a top-level "
                   "value pattern.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report implicit use of a negative untyped integer where an unsigned type is
// required.

bool error_0323_negative_unsigned_inference(NerdSource source,
                                            ErrorSpan  span,
                                            string     target_type)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Cannot infer negative integer as `" STRINGP "`",
                   STRINGV(target_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This value is negative but `" STRINGP "` is unsigned",
                        STRINGV(target_type));
    error_add_help(&error,
                   "Use a non-negative value here, or change the destination "
                   "type to a signed integer.");
    error_add_type_definitions(&error, target_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an integer range pattern whose bounds cannot match any value.

bool error_0324_invalid_on_range_bounds(NerdSource source,
                                        ErrorSpan  span,
                                        bool       inclusive)
{
    ErrorInfo error =
        error_init(source, span, "Block-form `on` range pattern is empty");
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This range cannot match any values");
    error_add_help(&error,
                   inclusive
                       ? "Use a lower bound that is less than or equal to the "
                         "upper bound for `..=` ranges."
                       : "Use a lower bound that is strictly less than the "
                         "upper bound for `..` ranges.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an invalid unary operator operand type.

bool error_0325_invalid_unary_operand(NerdSource source,
                                      ErrorSpan  span,
                                      string     operator_name,
                                      string     expected_type,
                                      string     actual_type)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Operator `" STRINGP "` requires `" STRINGP
                                 "`, found `" STRINGP "`",
                                 STRINGV(operator_name),
                                 STRINGV(expected_type),
                                 STRINGV(actual_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This operand has type `" STRINGP "`",
                        STRINGV(actual_type));
    // Pointers deliberately have no truthiness (see the pointers chapter), so
    // point `!pointer` at the explicit nil comparison instead.
    if (string_eq(operator_name, s("!")) &&
        error_type_is_pointer(actual_type)) {
        error_add_help(&error,
                       "Pointers have no truthiness; compare with `nil`, as "
                       "in `pointer == nil`.");
    } else {
        error_add_help(&error,
                       "Apply `" STRINGP "` only to `" STRINGP "` values.",
                       STRINGV(operator_name),
                       STRINGV(expected_type));
    }
    error_add_type_definitions(&error, expected_type);
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an invalid binary operator operand combination.

bool error_0326_invalid_binary_operands(NerdSource source,
                                        ErrorSpan  span,
                                        string     operator_name,
                                        string     expected_rule,
                                        string     left_type,
                                        string     right_type)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Operator `" STRINGP "` requires " STRINGP
                                 ", found `" STRINGP "` and `" STRINGP "`",
                                 STRINGV(operator_name),
                                 STRINGV(expected_rule),
                                 STRINGV(left_type),
                                 STRINGV(right_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "These operands have types `" STRINGP "` and `" STRINGP
                        "`",
                        STRINGV(left_type),
                        STRINGV(right_type));
    error_add_help(&error,
                   "Use `" STRINGP "` only with " STRINGP ".",
                   STRINGV(operator_name),
                   STRINGV(expected_rule));
    error_add_type_definitions(&error, left_type);
    error_add_type_definitions(&error, right_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a value-producing block-form `on` that is not exhaustive.

bool error_0327_non_exhaustive_on(NerdSource source, ErrorSpan span)
{
    ErrorInfo error = error_init(
        source,
        span,
        "Value-producing block-form `on` expressions must be exhaustive");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This `on` does not produce a value on every path");
    error_add_help(&error,
                   "Add an `else` branch, or use this `on` as a statement "
                   "when missing cases should be a no-op.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report `break` or `again` used outside a valid control-flow target.

bool error_0328_loop_control_outside_loop(NerdSource source,
                                          ErrorSpan  span,
                                          string     keyword)
{
    bool      is_break = string_eq(keyword, s("break"));
    ErrorInfo error = error_init(source,
                                 span,
                                 is_break ? "`break` can only be used inside a "
                                            "loop or expression block"
                                          : "`again` can only be used inside "
                                            "a loop");
    if (is_break) {
        error_add_reference(
            &error,
            ERROR_REF_PRIMARY,
            span,
            "This `break` is not inside a `for` loop or expression block");
        error_add_help(&error,
                       "Move `break` into a `for` loop or expression block.");
    } else {
        error_add_reference(&error,
                            ERROR_REF_PRIMARY,
                            span,
                            "This `again` is not inside a `for` loop");
        error_add_help(&error, "Move `again` into a `for` loop body.");
    }
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a value-producing expression block that can fall through.

bool error_0329_missing_expression_block_break(NerdSource source,
                                               ErrorSpan  span,
                                               string     type_name)
{
    ErrorInfo error = error_init(
        source,
        span,
        "Missing `break` for expression block returning `" STRINGP "`",
        STRINGV(type_name));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This expression block can reach the end without "
                        "breaking with a `" STRINGP "` value",
                        STRINGV(type_name));
    error_add_note(&error,
                   "Value-producing expression blocks must exit every "
                   "reachable path with `break <expr>`.");
    error_add_help(&error,
                   "Add `break <expr>` before the block ends or use a void "
                   "context if the block should not produce a value.");
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a labelled break or again that does not name an enclosing target.

bool error_0330_unknown_control_label(NerdSource source,
                                      ErrorSpan  span,
                                      string     label)
{
    ErrorInfo error = error_init(
        source, span, "Unknown control label `$" STRINGP "`", STRINGV(label));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "No enclosing expression block or loop has this label");
    error_add_help(&error,
                   "Use the label from an enclosing `$label { ... }` block "
                   "or `for ... $label { ... }` loop.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a labelled again that targets an expression block instead of a
// loop.

bool error_0331_continue_to_non_loop_label(NerdSource source,
                                           ErrorSpan  span,
                                           string     label)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "`again` label `$" STRINGP "` does not name a loop",
                   STRINGV(label));
    error_add_reference(
        &error,
        ERROR_REF_PRIMARY,
        span,
        "This label names an expression block, not a `for` loop");
    error_add_help(&error,
                   "Use `break $" STRINGP "` for an expression block, or "
                   "`again` to a `for ... $label { ... }` loop.",
                   STRINGV(label));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a finite value-producing loop expression without an exhaustion value.

bool error_0332_missing_loop_else(NerdSource source,
                                  ErrorSpan  span,
                                  string     type_name)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Missing `else` for loop expression returning `" STRINGP "`",
                   STRINGV(type_name));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This loop can finish normally without breaking with a "
                        "`" STRINGP "` value",
                        STRINGV(type_name));
    error_add_note(&error,
                   "Finite value-producing loop expressions must make normal "
                   "loop exhaustion explicit with `else { break <expr> }`.");
    error_add_help(
        &error,
        "Add an `else` block that breaks with the loop result, or "
        "make the loop infinite if normal exhaustion is impossible.");
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an `else` block on a loop that has no value-producing breaks.

bool error_0333_invalid_loop_else(NerdSource source, ErrorSpan span)
{
    ErrorInfo error = error_init(
        source, span, "Loop `else` requires a value-producing loop expression");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This `else` block has no matching value-producing "
                        "`break` in the loop");
    error_add_help(&error,
                   "Use `else` only on loops that return a value with "
                   "`break <expr>`, or remove the `else` block.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report reading mutable storage before every path has assigned it.

bool error_0334_read_before_assignment(NerdSource source,
                                       ErrorSpan  span,
                                       string     symbol,
                                       ErrorSpan  decl_span)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Cannot read `" STRINGP "` before it has been assigned",
                   STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP "` is read here",
                        STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        decl_span,
                        "`" STRINGP "` is declared with `undefined` here",
                        STRINGV(symbol));
    error_add_note(
        &error,
        "Variables declared with `undefined` must be assigned before they are "
        "read.");
    error_add_help(&error,
                   "Assign to `" STRINGP
                   "` on every path before using its value.",
                   STRINGV(symbol));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an unused function-local binding.

bool error_0335_unused_local(NerdSource source,
                             ErrorSpan  span,
                             string     symbol,
                             string     binding_kind)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Unused " STRINGP " `" STRINGP "`",
                                 STRINGV(binding_kind),
                                 STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This " STRINGP " is never read",
                        STRINGV(binding_kind));
    error_add_note(&error,
                   "Assigning to a variable does not count as using it.");
    error_add_help(
        &error,
        "Remove `" STRINGP
        "` or prefix the name with `_` if it is deliberately unused.",
        STRINGV(symbol));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a required parameter appearing after a parameter with a default value.

bool error_0336_required_param_after_default(NerdSource source,
                                             ErrorSpan  span,
                                             string     symbol)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Required parameter `" STRINGP
                                 "` cannot follow a defaulted parameter",
                                 STRINGV(symbol));
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This parameter has no default value");
    error_add_note(&error,
                   "Parameters with defaults must be the trailing parameters "
                   "in the signature.");
    error_add_help(&error,
                   "Move `" STRINGP
                   "` before the defaulted parameters or give it a default "
                   "value.",
                   STRINGV(symbol));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a default parameter on an FFI declaration.

bool error_0337_default_param_on_ffi(NerdSource source,
                                     ErrorSpan  span,
                                     string     symbol)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "FFI parameter `" STRINGP "` cannot have a default value",
                   STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This default value belongs to an FFI declaration");
    error_add_note(&error,
                   "FFI declarations describe the external function's exact C "
                   "signature.");
    error_add_help(&error,
                   "Remove the default value or wrap the FFI function in a "
                   "normal Nerd function with defaults.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a default parameter expression that references a later parameter.

bool error_0338_default_param_later_reference(NerdSource source,
                                              ErrorSpan  span,
                                              string     symbol)
{
    ErrorInfo error = error_init(
        source,
        span,
        "Default parameter cannot reference later parameter `" STRINGP "`",
        STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP
                        "` is not available while this default is evaluated",
                        STRINGV(symbol));
    error_add_note(&error,
                   "Default arguments are evaluated at the call site from left "
                   "to right.");
    error_add_help(&error,
                   "Only reference parameters that appear earlier in the "
                   "signature.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report generic syntax that is parsed before semantic support is complete.

bool error_0339_generics_not_implemented(NerdSource source,
                                         ErrorSpan  span,
                                         string     construct)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Generics are not implemented for `" STRINGP "` yet",
                   STRINGV(construct));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This generic syntax is recognised but not lowered");
    error_add_note(&error,
                   "The parser and formatter understand the square-bracket "
                   "generic syntax, but semantic instantiation is still in "
                   "progress.");
    error_add_help(&error, "Use a concrete non-generic declaration for now.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a positional override of a defaulted parameter.

bool error_0367_default_argument_requires_name(NerdSource source,
                                               ErrorSpan  span,
                                               string     parameter)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Defaulted parameter `" STRINGP
                                 "` requires a named argument",
                                 STRINGV(parameter));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This argument must be named `" STRINGP "`",
                        STRINGV(parameter));
    error_add_help(&error,
                   "Write `" STRINGP
                   " = ...` or omit the argument to use its default.",
                   STRINGV(parameter));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a named call argument that does not match the parameter at this
// position.

bool error_0340_named_argument_position(NerdSource source,
                                        ErrorSpan  span,
                                        string     expected,
                                        string     found)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Named argument `" STRINGP
                                 "` does not match parameter `" STRINGP "`",
                                 STRINGV(found),
                                 STRINGV(expected));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This argument is named `" STRINGP "`",
                        STRINGV(found));
    error_add_note(&error,
                   "Named arguments are currently checked in parameter order.");
    error_add_help(
        &error,
        "Move `" STRINGP
        " = ...` to the matching parameter position or provide `" STRINGP
        " = ...` here.",
        STRINGV(found),
        STRINGV(expected));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a public record field whose type names a private declaration.

bool error_0341_private_type_in_public_field(NerdSource source,
                                             ErrorSpan  span,
                                             string     public_type,
                                             string     private_type)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Public type `" STRINGP
                                 "` exposes private type `" STRINGP "`",
                                 STRINGV(public_type),
                                 STRINGV(private_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP "` is private to this module",
                        STRINGV(private_type));
    error_add_note(&error,
                   "Public plex and union fields are part of the module's "
                   "public API.");
    error_add_help(&error,
                   "Make `" STRINGP
                   "` public or hide it behind a private implementation "
                   "detail that is not stored in the public field list.",
                   STRINGV(private_type));
    error_add_type_definitions(&error, public_type);
    error_add_type_definitions(&error, private_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an enum variant whose discriminant duplicates an earlier variant.

bool error_0342_duplicate_enum_discriminant(NerdSource source,
                                            ErrorSpan  span,
                                            i64        value,
                                            ErrorSpan  previous_span)
{
    ErrorInfo error = error_init(
        source, span, "Duplicate enum discriminant value `%lld`", value);
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This variant also uses value `%lld`",
                        value);
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        previous_span,
                        "Previous variant with value `%lld` is here",
                        value);
    error_add_help(&error,
                   "Give one of the variants a distinct explicit value, or "
                   "remove the explicit value so the implicit sequence does "
                   "not collide.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a repeated variant name in one enum.

bool error_0343_duplicate_enum_variant(NerdSource source,
                                       ErrorSpan  span,
                                       string     symbol,
                                       ErrorSpan  previous_span)
{
    ErrorInfo error = error_init(
        source, span, "Duplicate enum variant `" STRINGP "`", STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This variant reuses `" STRINGP "`",
                        STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        previous_span,
                        "Previous variant `" STRINGP "` is here",
                        STRINGV(symbol));
    error_add_help(
        &error,
        "Rename one of the variants so every variant in the enum is unique.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a type-qualified impl function call whose candidate is not a valid
// associated function.

bool error_0344_invalid_associated_function_return(NerdSource source,
                                                   ErrorSpan  span,
                                                   string     symbol)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Impl function `" STRINGP
                                 "` cannot be called as an associated function",
                                 STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP
                        "` is called through a type, so its return type must "
                        "contain `Self`",
                        STRINGV(symbol));
    error_add_help(&error,
                   "Change the impl function return type to `Self`, `^Self`, "
                   "or a type such as `?Self`, or call it through a "
                   "receiver value.");
    error_render(&error);
    return false;
}

bool error_0344_unrelated_impl_function(NerdSource source,
                                        ErrorSpan  span,
                                        string     symbol)
{
    ErrorInfo error = error_init(
        source,
        span,
        "Impl function `" STRINGP
        "` has no receiver or return type related to the impl target",
        STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "The first parameter must be the impl target or a "
                        "pointer to it, or the return type must contain it");
    error_add_help(
        &error,
        "Use `Self` or the explicit target type for a receiver or factory "
        "return type, or move this function outside the impl block.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an expression statement that discards a non-void value.

bool error_0345_discarded_value(NerdSource source,
                                ErrorSpan  span,
                                string     type_name)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Expression result of type `" STRINGP "` is not used",
                   STRINGV(type_name));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This expression produces a value, but the value is "
                        "discarded");
    error_add_note(&error,
                   "Only `void` expressions can be used as standalone "
                   "statements.");
    error_add_help(&error,
                   "Bind the result to `_` when the value is intentionally "
                   "ignored.");
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

bool error_0346_unknown_ffi_symbol(NerdSource source,
                                   ErrorSpan  span,
                                   string     symbol,
                                   string     library)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Foreign symbol `" STRINGP
                                 "` was not found in `" STRINGP "`",
                                 STRINGV(symbol),
                                 STRINGV(library));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This FFI declaration links to `" STRINGP "`",
                        STRINGV(symbol));
    error_add_note(&error,
                   "Windows API names that are macros in C headers often need "
                   "an explicit `A` or `W` foreign symbol name in Nerd.");
    error_add_help(&error,
                   "Use `local_name :: foreign_name (...)` with the real "
                   "exported symbol, or move the declaration to the library "
                   "that exports it.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report use of a function-local binding marked deliberately unused.

bool error_0347_used_underscore_local(NerdSource source,
                                      ErrorSpan  use_span,
                                      ErrorSpan  decl_span,
                                      string     symbol,
                                      string     binding_kind)
{
    ErrorInfo error =
        error_init(source,
                   use_span,
                   "Used " STRINGP " `" STRINGP "` marked as unused",
                   STRINGV(binding_kind),
                   STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        use_span,
                        "This read uses `" STRINGP "`",
                        STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        decl_span,
                        "`" STRINGP "` is marked unused by its leading `_`",
                        STRINGV(symbol));
    error_add_note(
        &error,
        "Leading `_` names are reserved for bindings that are deliberately "
        "unused.");
    error_add_help(&error,
                   "Rename `" STRINGP
                   "` without the leading `_` now that it is used.",
                   STRINGV(symbol));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a receiver method call that could resolve through multiple trait
// implementations.

bool error_0348_ambiguous_method_call(NerdSource source,
                                      ErrorSpan  span,
                                      string     symbol)
{
    ErrorInfo error = error_init(
        source, span, "Ambiguous method call `" STRINGP "`", STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "Multiple trait implementations provide `" STRINGP
                        "` for this receiver type",
                        STRINGV(symbol));
    error_add_help(&error,
                   "Call an inherent method with a unique name, or use an "
                   "explicit trait call such as `Trait.member(value, ...)`.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a bare call to a trait member name.

bool error_0349_unqualified_trait_member_call(NerdSource source,
                                              ErrorSpan  span,
                                              string     member,
                                              string     trait)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Trait member `" STRINGP "` must be called explicitly",
                   STRINGV(member));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP "` is a member of trait `" STRINGP "`",
                        STRINGV(member),
                        STRINGV(trait));
    error_add_help(&error,
                   "Use receiver syntax, `" STRINGP "." STRINGP
                   "(value, ...)`, or `" STRINGP "[Type]." STRINGP "(...)`.",
                   STRINGV(trait),
                   STRINGV(member),
                   STRINGV(trait),
                   STRINGV(member));
    error_add_type_definitions(&error, trait);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a value-bearing return in a function that does not return a value.

bool error_0350_unexpected_return_value(NerdSource source, ErrorSpan span)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Cannot return a value from a function with no return type");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This `return` provides a value, but the function "
                        "returns no value");
    error_add_note(&error,
                   "Functions written without `-> Type` return no value.");
    error_add_help(&error,
                   "Remove the returned expression, or add `-> Type` to the "
                   "function signature.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report an `else` block on a syntactically infinite loop.

bool error_0351_loop_else_on_infinite_loop(NerdSource source, ErrorSpan span)
{
    ErrorInfo error =
        error_init(source, span, "Loop `else` cannot run on an infinite loop");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This `else` block is unreachable because the loop has "
                        "no exhaustion condition");
    error_add_note(&error,
                   "Loop `else` blocks run only when a finite loop exhausts "
                   "without `break`.");
    error_add_help(&error,
                   "Remove the `else` block, add a loop condition, or use "
                   "`break` to handle the exit path explicitly.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a trait implementation that omits required members.

bool error_0352_missing_trait_impl_members(NerdSource source,
                                           ErrorSpan  span,
                                           string     trait,
                                           string     missing_members,
                                           u32        missing_member_count)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Trait implementation is missing required member%s",
                   missing_member_count == 1 ? "" : "s");
    error_add_reference(
        &error,
        ERROR_REF_PRIMARY,
        span,
        "This implementation does not define every member required by `" STRINGP
        "`",
        STRINGV(trait));
    error_add_note(&error,
                   "Missing member%s: " STRINGP,
                   missing_member_count == 1 ? "" : "s",
                   STRINGV(missing_members));
    error_add_help(&error,
                   "Add the missing member%s to this `impl` block.",
                   missing_member_count == 1 ? "" : "s");
    error_add_type_definitions(&error, trait);
    error_render(&error);
    return false;
}

bool error_0353_unknown_member(NerdSource source,
                               ErrorSpan  span,
                               string     member,
                               string     receiver_type,
                               string     suggestion)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Unknown member `" STRINGP "` for `" STRINGP "`",
                   STRINGV(member),
                   STRINGV(receiver_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP "` has no field or method named `" STRINGP
                        "`",
                        STRINGV(receiver_type),
                        STRINGV(member));
    if (suggestion.count > 0) {
        error_add_help(
            &error, "Did you mean `." STRINGP "`?", STRINGV(suggestion));
    } else {
        error_add_help(&error,
                       "Use a field or method that exists on `" STRINGP "`.",
                       STRINGV(receiver_type));
    }
    error_add_type_definitions(&error, receiver_type);
    error_render(&error);
    return false;
}

bool error_0354_private_method(NerdSource source,
                               ErrorSpan  span,
                               string     method,
                               string     receiver_type,
                               string     module)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Method `" STRINGP "` for `" STRINGP "` is private",
                   STRINGV(method),
                   STRINGV(receiver_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP "` exists for `" STRINGP
                        "`, but it is not visible from this module",
                        STRINGV(method),
                        STRINGV(receiver_type));
    error_add_note(&error,
                   "The method is defined in module `" STRINGP "`.",
                   STRINGV(module));
    error_add_help(&error,
                   "Mark `" STRINGP
                   "` as `pub` in that module, or call it from inside the "
                   "module.",
                   STRINGV(method));
    error_add_type_definitions(&error, receiver_type);
    error_render(&error);
    return false;
}

bool error_0355_trait_generic_argument_count(NerdSource source,
                                             ErrorSpan  span,
                                             string     trait,
                                             u32        expected_count,
                                             u32        actual_count,
                                             string     missing_params)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Generic trait `" STRINGP
                                 "` expects %u type argument%s, found %u",
                                 STRINGV(trait),
                                 expected_count,
                                 expected_count == 1 ? "" : "s",
                                 actual_count);
    if (actual_count < expected_count && missing_params.count > 0) {
        error_add_reference(&error,
                            ERROR_REF_PRIMARY,
                            span,
                            "Trait generic parameter%s `" STRINGP
                            "` cannot be inferred from this constraint",
                            expected_count - actual_count == 1 ? "" : "s",
                            STRINGV(missing_params));
    } else {
        error_add_reference(&error,
                            ERROR_REF_PRIMARY,
                            span,
                            "This trait constraint has the wrong number of "
                            "type arguments");
    }
    error_add_help(&error,
                   "Provide exactly %u explicit type argument%s for `" STRINGP
                   "`.",
                   expected_count,
                   expected_count == 1 ? "" : "s",
                   STRINGV(trait));
    error_add_type_definitions(&error, trait);
    error_render(&error);
    return false;
}

bool error_0356_atomic_pointer_operation(NerdSource source,
                                         ErrorSpan  span,
                                         string     operation)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Cannot " STRINGP " an atomic pointer",
                                 STRINGV(operation));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`atomic[^T]` stores a pointer atomically; it is not "
                        "itself an ordinary pointer");
    error_add_help(&error,
                   "Load the value into an ordinary pointer first, for example "
                   "`pointer := atomic_pointer.load()`.");
    error_add_note(&error,
                   "Atomicity of the pointer does not protect the pointee's "
                   "lifetime or fields.");
    error_render(&error);
    return false;
}

bool error_0357_runtime_compile_time_argument(NerdSource source,
                                              ErrorSpan  span,
                                              string     parameter)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Argument for compile-time parameter `" STRINGP
                                 "` is not constant",
                                 STRINGV(parameter));
    error_add_reference(
        &error, ERROR_REF_PRIMARY, span, "This value is only known at runtime");
    error_add_help(&error,
                   "Branch on the runtime value and call the function with an "
                   "explicit constant in each branch.");
    error_render(&error);
    return false;
}

bool error_0358_atomic_ffi_type(NerdSource source,
                                ErrorSpan  span,
                                string     position)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Atomic storage cannot be used as an FFI " STRINGP,
                   STRINGV(position));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`atomic[T]` has no promised C ABI representation");
    error_add_help(&error,
                   "Pass an ordinary `T` value, or pass explicitly designed "
                   "opaque storage through a pointer.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------

bool error_0359_typed_binding_uses_const_operator(NerdSource source,
                                                  ErrorSpan  span,
                                                  string     type_name)
{
    ErrorInfo error =
        error_init(source, span, "Invalid typed variable declaration");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP "` is a type, not an assignment target",
                        STRINGV(type_name));
    error_add_note(
        &error,
        "`::` starts a constant binding, so the following `=` is parsed as an "
        "assignment");
    error_add_help(&error,
                   "Use `name : " STRINGP
                   " = value` for a typed variable declaration",
                   STRINGV(type_name));
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

bool error_0360_plex_use_requires_plex(NerdSource source,
                                       ErrorSpan  span,
                                       string     actual_type)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Embedded plex use requires a plex type, not `" STRINGP "`",
                   STRINGV(actual_type));
    error_add_help(&error,
                   "Use `use T` only when `T` resolves to a plex type.");
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

bool error_0361_duplicate_plex_use(NerdSource source,
                                   ErrorSpan  span,
                                   string     type_name)
{
    ErrorInfo error =
        error_init(source,
                   span,
                   "Plex type `" STRINGP "` is embedded more than once",
                   STRINGV(type_name));
    error_add_help(&error,
                   "Each plex may use a generic type declaration only once.");
    error_add_type_definitions(&error, type_name);
    error_render(&error);
    return false;
}

bool error_0362_conflicting_plex_field(NerdSource source,
                                       ErrorSpan  span,
                                       string     field_name)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Embedded plex field `" STRINGP
                                 "` conflicts with another field",
                                 STRINGV(field_name));
    error_add_help(
        &error, "Rename the field or remove one of the conflicting plex uses.");
    error_render(&error);
    return false;
}

bool error_0363_incompatible_propagation(NerdSource source,
                                         ErrorSpan  span,
                                         string     failure_type,
                                         string     return_type,
                                         string     suggested_return_type)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Cannot propagate `" STRINGP
                                 "` from a function returning `" STRINGP "`",
                                 STRINGV(failure_type),
                                 STRINGV(return_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "This `?` can return `" STRINGP "` to the caller",
                        STRINGV(failure_type));
    error_add_note(&error,
                   "The enclosing function has no compatible failure channel");
    error_add_help(&error,
                   "Handle the failure here, or change the function return "
                   "type to `" STRINGP "`",
                   STRINGV(suggested_return_type));
    error_add_type_definitions(&error, failure_type);
    error_add_type_definitions(&error, return_type);
    error_add_type_definitions(&error, suggested_return_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a receiver method called through its impl type.

bool error_0364_receiver_method_called_through_type(NerdSource source,
                                                    ErrorSpan  span,
                                                    string     symbol)
{
    ErrorInfo error = error_init(source,
                                 span,
                                 "Receiver method `" STRINGP
                                 "` cannot be called through a type",
                                 STRINGV(symbol));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        span,
                        "`" STRINGP "` requires a receiver value",
                        STRINGV(symbol));
    error_add_help(&error,
                   "Call the method through a value, for example "
                   "`value." STRINGP "()`.",
                   STRINGV(symbol));
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a braced `on` branch used where the `on` must produce a value.

bool error_0365_on_branch_block_has_no_value(NerdSource source,
                                             ErrorSpan  on_span,
                                             ErrorSpan  branch_span)
{
    ErrorInfo error =
        error_init(source, on_span, "`on` expression does not produce a value");
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        on_span,
                        "This `on` expression has type `void`");
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        branch_span,
                        "This braced branch is a statement block");
    error_add_help(&error,
                   "Write each result expression directly, or use an "
                   "expression block `${ ... }` with `break <value>` in each "
                   "branch.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Report a payload binder applied to a value without extractable variants.

bool error_0366_invalid_on_extraction_type(NerdSource source,
                                           ErrorSpan  value_span,
                                           ErrorSpan  binder_span,
                                           string     actual_type)
{
    ErrorInfo error =
        error_init(source,
                   binder_span,
                   "Cannot extract an `on` payload from `" STRINGP "`",
                   STRINGV(actual_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        binder_span,
                        "This binder requires a success or error payload");
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        value_span,
                        "This expression has type `" STRINGP "`",
                        STRINGV(actual_type));
    error_add_help(&error,
                   "Remove the extraction binder to branch on this value, or "
                   "match an optional or result value that carries a payload.");
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------

bool error_0368_invalid_undo(NerdSource source, ErrorSpan span, cstr reason)
{
    ErrorInfo error = error_init(source, span, "Invalid `undo` statement");
    error_add_reference(&error, ERROR_REF_PRIMARY, span, "%s", reason);
    error_add_help(
        &error,
        "Use `undo` inside an optional- or result-returning function, "
        "with cleanup that does not return or propagate failure.");
    error_render(&error);
    return false;
}

//------------------------------------------------------------------------------
// Error-channel patterns only select failures from result subjects.

bool error_0369_invalid_error_pattern(NerdSource source,
                                      ErrorSpan  pattern_span,
                                      ErrorSpan  value_span,
                                      string     actual_type,
                                      bool       postfix)
{
    ErrorInfo error = error_init(
        source,
        pattern_span,
        "Error-channel pattern requires a result value, found `" STRINGP "`",
        STRINGV(actual_type));
    error_add_reference(&error,
                        ERROR_REF_PRIMARY,
                        pattern_span,
                        "This pattern selects an error channel");
    error_add_reference(&error,
                        ERROR_REF_SECONDARY,
                        value_span,
                        "This `on` subject has type `" STRINGP "`",
                        STRINGV(actual_type));
    if (postfix) {
        error_add_help(&error,
                       "Remove `!` to match this value directly; error-channel "
                       "patterns require a result subject of type `T\\U`.");
    } else {
        error_add_help(
            &error,
            "Match this value in the first pattern table; an error pattern "
            "table requires a result subject of type `T\\U`.");
    }
    error_add_type_definitions(&error, actual_type);
    error_render(&error);
    return false;
}

bool error_0305_immutable_tuple_field(NerdSource source,
                                      ErrorSpan  span,
                                      string     root)
{
    ErrorInfo info = error_init(
        source,
        span,
        "Cannot assign to tuple field rooted in immutable `" STRINGP "`",
        STRINGV(root));
    error_add_reference(&info,
                        ERROR_REF_PRIMARY,
                        span,
                        "This tuple field is part of immutable storage");
    error_add_help(
        &info,
        "Use a mutable binding or pass a pointer to mutable tuple storage.");
    error_render(&info);
    return false;
}
