/// AKSUM 2.1 Self-Hosting Compiler — AST Nodes & Type Constants

import "std/core";
import "std/collections";
import "std/str";

/// Type tags used across AST, Sema, and Codegen
const TY_UNKNOWN = 0;
const TY_I64     = 1;
const TY_I8      = 2;
const TY_I16     = 3;
const TY_I32     = 4;
const TY_U8      = 5;
const TY_U16     = 6;
const TY_U32     = 7;
const TY_U64     = 8;
const TY_F32     = 9;
const TY_F64     = 10;
const TY_BOOL    = 11;
const TY_CHAR    = 12;
const TY_STR     = 13;
const TY_VOID    = 14;
const TY_ARRAY   = 15;
const TY_STRUCT  = 16;
const TY_ENUM    = 17;
const TY_PTR     = 18;
const TY_FN      = 19;
const TY_TUPLE   = 20;
const TY_FUTURE  = 21;

/// AST Node Kinds
const NK_PROGRAM     = 1;
const NK_IMPORT      = 2;
const NK_CONST       = 3;
const NK_STRUCT      = 4;
const NK_ENUM        = 5;
const NK_TRAIT       = 6;
const NK_IMPL        = 7;
const NK_EXTERN      = 8;
const NK_FUNC        = 9;

const NK_VAR         = 20;
const NK_TUPLE_DEST  = 21;
const NK_BLOCK       = 22;
const NK_RETURN      = 23;
const NK_IF          = 24;
const NK_WHILE       = 25;
const NK_FOR         = 26;
const NK_FOR_IN      = 27;
const NK_SWITCH      = 28;
const NK_MATCH       = 29;
const NK_BREAK       = 30;
const NK_CONTINUE    = 31;
const NK_DEFER       = 32;
const NK_EXPR_STMT   = 33;
const NK_ASSIGN      = 34;
const NK_UNSAFE      = 35;

const NK_INT         = 40;
const NK_FLOAT       = 41;
const NK_STR         = 42;
const NK_CHAR        = 43;
const NK_BOOL        = 44;
const NK_IDENT       = 45;
const NK_BINOP       = 46;
const NK_UNOP        = 47;
const NK_CAST        = 48;
const NK_CALL        = 49;
const NK_METHOD_CALL = 50;
const NK_FIELD       = 51;
const NK_INDEX       = 52;
const NK_ARRAY_LIT   = 53;
const NK_ARRAY_REP   = 54;
const NK_STRUCT_LIT  = 55;
const NK_TUPLE_LIT   = 56;
const NK_ENUM_INIT   = 57;
const NK_CLOSURE     = 58;
const NK_AWAIT       = 59;
const NK_SIZEOF      = 60;
const NK_ALIGNOF     = 61;

/// Helper descriptors stored inside vec1/vec2:
/// Param/Field item (32 bytes): [0]=name_ptr, [8]=type_tag, [16]=type_name_ptr, [24]=default_node
func param_new(name: str, ty: int, ty_name: str, def_node: int): int {
    var p = __ak_alloc(32);
    __ak_mem_write64(p, 0, __ak_str_ptr(name));
    __ak_mem_write64(p, 8, ty);
    __ak_mem_write64(p, 16, __ak_str_ptr(ty_name));
    __ak_mem_write64(p, 24, def_node);
    return p;
}
func param_name(p: int): str { return __ak_ptr_to_str(__ak_mem_read64(p, 0)); }
func param_ty(p: int): int { return __ak_mem_read64(p, 8); }
func param_ty_name(p: int): str { return __ak_ptr_to_str(__ak_mem_read64(p, 16)); }
func param_def(p: int): int { return __ak_mem_read64(p, 24); }

/// Switch / Match Arm (32 bytes): [0]=tag_or_name_ptr, [8]=val1, [16]=bind_vec, [24]=body_node
func arm_new(name: str, val1: int, binds: int, body: int): int {
    var a = __ak_alloc(32);
    __ak_mem_write64(a, 0, __ak_str_ptr(name));
    __ak_mem_write64(a, 8, val1);
    __ak_mem_write64(a, 16, binds);
    __ak_mem_write64(a, 24, body);
    return a;
}
func arm_name(a: int): str { return __ak_ptr_to_str(__ak_mem_read64(a, 0)); }
func arm_val(a: int): int { return __ak_mem_read64(a, 8); }
func arm_binds(a: int): int { return __ak_mem_read64(a, 16); }
func arm_body(a: int): int { return __ak_mem_read64(a, 24); }

/// AST Node layout (96 bytes):
///  [0]  kind
///  [8]  line
///  [16] col
///  [24] s1 (str ptr)
///  [32] s2 (str ptr)
///  [40] v1 (int)
///  [48] v2 (int)
///  [56] n1 (node)
///  [64] n2 (node)
///  [72] n3 (node)
///  [80] vec1 (vec)
///  [88] vec2 (vec)
func ast_new(kind: int, line: int, col: int): int {
    var n = __ak_alloc(96);
    __ak_mem_write64(n, 0, kind);
    __ak_mem_write64(n, 8, line);
    __ak_mem_write64(n, 16, col);
    __ak_mem_write64(n, 24, __ak_str_ptr(""));
    __ak_mem_write64(n, 32, __ak_str_ptr(""));
    __ak_mem_write64(n, 40, 0);
    __ak_mem_write64(n, 48, 0);
    __ak_mem_write64(n, 56, 0);
    __ak_mem_write64(n, 64, 0);
    __ak_mem_write64(n, 72, 0);
    __ak_mem_write64(n, 80, 0);
    __ak_mem_write64(n, 88, 0);
    return n;
}

func ast_kind(n: int): int { return __ak_mem_read64(n, 0); }
func ast_line(n: int): int { return __ak_mem_read64(n, 8); }
func ast_col(n: int): int { return __ak_mem_read64(n, 16); }
func ast_s1(n: int): str { return __ak_ptr_to_str(__ak_mem_read64(n, 24)); }
func ast_s2(n: int): str { return __ak_ptr_to_str(__ak_mem_read64(n, 32)); }
func ast_v1(n: int): int { return __ak_mem_read64(n, 40); }
func ast_v2(n: int): int { return __ak_mem_read64(n, 48); }
func ast_n1(n: int): int { return __ak_mem_read64(n, 56); }
func ast_n2(n: int): int { return __ak_mem_read64(n, 64); }
func ast_n3(n: int): int { return __ak_mem_read64(n, 72); }
func ast_vec1(n: int): int { return __ak_mem_read64(n, 80); }
func ast_vec2(n: int): int { return __ak_mem_read64(n, 88); }

func ast_set_s1(n: int, s: str): void { __ak_mem_write64(n, 24, __ak_str_ptr(s)); }
func ast_set_s2(n: int, s: str): void { __ak_mem_write64(n, 32, __ak_str_ptr(s)); }
func ast_set_v1(n: int, v: int): void { __ak_mem_write64(n, 40, v); }
func ast_set_v2(n: int, v: int): void { __ak_mem_write64(n, 48, v); }
func ast_set_n1(n: int, c: int): void { __ak_mem_write64(n, 56, c); }
func ast_set_n2(n: int, c: int): void { __ak_mem_write64(n, 64, c); }
func ast_set_n3(n: int, c: int): void { __ak_mem_write64(n, 72, c); }
func ast_set_vec1(n: int, v: int): void { __ak_mem_write64(n, 80, v); }
func ast_set_vec2(n: int, v: int): void { __ak_mem_write64(n, 88, v); }

func ty_from_name(name: str): int {
    if (name == "int" || name == "i64" || name == "ቁጥር" || name == "ኢ64") { return TY_I64; }
    if (name == "i8" || name == "ኢ8") { return TY_I8; }
    if (name == "i16" || name == "ኢ16") { return TY_I16; }
    if (name == "i32" || name == "ኢ32") { return TY_I32; }
    if (name == "u8") { return TY_U8; }
    if (name == "u16") { return TY_U16; }
    if (name == "u32") { return TY_U32; }
    if (name == "u64" || name == "usize") { return TY_U64; }
    if (name == "f32") { return TY_F32; }
    if (name == "float" || name == "f64" || name == "ነጥብ") { return TY_F64; }
    if (name == "bool" || name == "እውነት_ሐሰት") { return TY_BOOL; }
    if (name == "char" || name == "ቁምፊ") { return TY_CHAR; }
    if (name == "str" || name == "string" || name == "ጽሑፍ") { return TY_STR; }
    if (name == "void" || name == "ባዶ") { return TY_VOID; }
    return TY_STRUCT;
}

func ty_is_unsigned(ty: int): bool {
    return ty == TY_U8 || ty == TY_U16 || ty == TY_U32 || ty == TY_U64;
}

func ty_is_float(ty: int): bool {
    return ty == TY_F32 || ty == TY_F64;
}

func ty_byte_size(ty: int): int {
    if (ty == TY_I8 || ty == TY_U8 || ty == TY_BOOL) { return 1; }
    if (ty == TY_I16 || ty == TY_U16) { return 2; }
    if (ty == TY_I32 || ty == TY_U32 || ty == TY_F32 || ty == TY_CHAR) { return 4; }
    if (ty == TY_VOID) { return 0; }
    return 8;
}
