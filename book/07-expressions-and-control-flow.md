# Chapter 7 — Expressions and Control Flow

**Edition basis:** AKSUM 3.0.1 C11 parser. The examples in this chapter illustrate parser forms; only files under book/examples are automatically compiled and executed by the book workflow. A grammar fragment is not a verified executable until it is added to that fixture set and passes the release compiler.

Control flow decides which statements execute and how often. AKSUM's parser constructs separate AST nodes for conditionals, while loops, C-style for loops, for-in loops, switch statements, break, continue, and defer. The parser also has explicit expression parsing and assignment-target validation. These are not merely textual substitutions for C.

## 7.1 Expressions and statements are different things

An expression computes a value or denotes a callable/assignable location. A statement performs an action in the surrounding block. The parser represents binary expressions, unary expressions, calls, literals, identifiers, casts, member access, indexing, assignments, and control-flow statements with distinct AST node kinds.

For example, in the expression:

~~~aksum
a + b * c
~~~

the parser builds an expression tree according to operator precedence. The compiler does not need to preserve the original spacing to understand that multiplication binds more tightly than addition.

A statement such as a variable declaration or return statement is parsed by the statement parser. A function body is a block containing a sequence of statements.

## 7.2 Assignment targets

The assignment parser first parses a left-hand expression. If the next token is an assignment operator, it verifies that the left-hand expression can be an assignment target.

The parser explicitly recognizes these target forms:

- An identifier, such as a variable name.
- An indexed expression, such as an array element.
- A member expression, such as a structure field.
- A dereference expression, where the left side is a unary star expression.

~~~aksum
count = count + 1;
items[index] = value;
record.name = "Aksum";
*pointer = value;
~~~

The parser rejects an invalid assignment target, such as trying to assign to a computed sum. Whether a syntactically valid target is mutable, initialized, in scope, or safe to write is a semantic-analysis question.

Compound assignment tokens recognized by the assignment parser include +=, -=, *=, and /=. Although the lexer also recognizes %=, the parser's assignment branch shown here does not include it. Do not document %= as a supported compound-assignment statement unless a later parser change adds it and tests it.

## 7.3 Conditional statements

The parser reads an if keyword, parses a condition expression, requires an opening brace, and parses the then block. An optional else is followed either by another if statement or by a brace-delimited block.

~~~aksum
if (score >= 50) {
    passed = true;
} else {
    passed = false;
}
~~~

The Ge'ez keyword forms use the same token categories:

~~~aksum
ከሆነ (ውጤት >= 50) {
    ተሳክቷል = እውነት;
} ሌላ {
    ተሳክቷል = ሐሰት;
}
~~~

The parentheses around the condition are shown in the examples because they improve readability. The parser calls parse_expression directly after if and then expects a brace; it does not require a parenthesis token as a separate grammar delimiter.

### Else-if

The parser recognizes an else followed immediately by another if and parses it recursively. This gives a chain of mutually exclusive conditions:

~~~aksum
if (temperature < 0) {
    state = 0;
} else if (temperature < 20) {
    state = 1;
} else {
    state = 2;
}
~~~

This is a nested AST structure, not a special else-if token.

## 7.4 While loops

A while statement consists of the while keyword, a condition expression, and a brace-delimited body.

~~~aksum
var remaining: i64 = 3;
while (remaining > 0) {
    remaining -= 1;
}
~~~

Ge'ez form:

~~~aksum
ለውጥ ቀሪ: i64 = 3;
እስከ (ቀሪ > 0) {
    ቀሪ -= 1;
}
~~~

A while loop tests its condition before entering the body. If the condition is false initially, the body is skipped. If the condition never becomes false and no control-flow statement exits the loop, the loop does not terminate normally.

The parser constructs an AST_WHILE node containing a condition and body. It does not execute the loop during parsing.

## 7.5 C-style for loops

The C-style for form has three clauses separated by semicolons:

1. Initialization.
2. Condition.
3. Update expression.

~~~aksum
for (var i: i64 = 0; i < 5; i += 1) {
    total += i;
}
~~~

The parser permits the initialization clause to be a var declaration, a const declaration, or an assignment/expression. The condition and update clauses may be absent in the grammar positions where the parser checks for a semicolon or closing brace.

The semicolons inside the header are required by the parser. They are not optional stylistic punctuation.

The for loop can be written with or without parentheses around the header because the parser checks for an optional opening parenthesis before reading the clauses. For readability, use parentheses in ordinary code.

## 7.6 For-in loops and ranges

The parser recognizes a for-in form when an identifier is followed by the in keyword. The lexer maps in and ውስጥ to TOKEN_KW_IN.

~~~aksum
for item in collection {
    process(item);
}
~~~

The parser also recognizes a range expression after the iterable expression. It distinguishes an exclusive range operator .. from an inclusive range operator ..=.

~~~aksum
for index in 0..5 {
    total += index;
}

for index in 1..=5 {
    total += index;
}
~~~

The AST records the loop variable, iterable expression, optional range end, and whether the range is inclusive. The exact iteration protocol for arbitrary collections is a semantic/runtime feature; do not assume every type is iterable just because the parser can construct a for-in node.

Ge'ez keyword spelling:

~~~aksum
ለ index ውስጥ 1..=5 {
    total += index;
}
~~~

## 7.7 Switch statements

The parser reads a switch keyword, a discriminant expression, and a brace-delimited list of case/default arms. Each case has a value expression and a colon. The default arm has no value expression and also ends its label with a colon.

~~~aksum
switch status {
    case 0:
        message = "ready";
    case 1:
        message = "busy";
    default:
        message = "unknown";
}
~~~

Ge'ez keyword spellings from the C11 token table are ወደ for switch, ጉዳይ for case, and ነባሪ for default.

The parser accepts a case body as either a brace-delimited block or a sequence of statements continuing until the next case, default, closing brace, or end of file. Braces around each case body can make the scope and grouping clearer.

~~~aksum
ወደ status {
    ጉዳይ 0: {
        message = "ready";
    }
    ጉዳይ 1: {
        message = "busy";
    }
    ነባሪ: {
        message = "unknown";
    }
}
~~~

The parser's construction of switch cases is visible in parse_switch_stmt. Exhaustiveness, duplicate-case detection, fall-through policy, and whether every branch must terminate are semantic or lowering rules; consult the analyzer and tests before asserting a particular rule.

## 7.8 Break and continue

The parser recognizes break and continue as separate statement kinds. Their Ge'ez keyword spellings are ሰብስብ and ቀጥል.

- break requests exit from the enclosing loop or switch context.
- continue requests the next iteration of the enclosing loop.

~~~aksum
while (true) {
    if (finished) {
        break;
    }
    if (skip_this_item) {
        continue;
    }
    process_item();
}
~~~

Use these statements only in contexts where the semantic analyzer permits them. The parser can recognize the token independently of whether a valid enclosing loop exists.

## 7.9 Defer

The keyword defer (Ge'ez spelling አስተናግድ) is parsed as a statement whose payload is another statement.

~~~aksum
defer close_resource();
perform_work();
~~~

The parser creates AST_DEFER and stores the parsed statement. This tells us the syntax tree records a deferred action. It does not, by itself, establish the exact execution order, panic behavior, or interaction with return/break/continue. Those details must be verified from the semantic/lowering/runtime implementation and tests before they are taught as guarantees.

## 7.10 Static assertions

The parser has a special look-ahead for the contextual identifiers static_assert, const_assert, and ቋሚ_ማረጋገጫ when followed by a parenthesized form. It then parses a condition and an optional string-literal message.

~~~aksum
static_assert(2 + 2 == 4, "arithmetic invariant");
~~~

This is a useful distinction: static_assert is not in the lexer keyword table. It is recognized contextually by the parser as an identifier in a particular syntactic position.

Whether the condition must be a compile-time constant and exactly when the diagnostic is emitted are semantic/compiler behavior, not a consequence of the parser routine alone.

## 7.11 Blocks and semicolon handling

A block begins with an opening brace and ends with a closing brace. The parser repeatedly parses statements until it reaches the closing brace or end of file. After each statement it consumes optional semicolons.

This means semicolon handling is not identical in every grammar position:

- The C-style for header explicitly requires its two separator semicolons.
- A switch label requires a colon.
- A block parser consumes optional semicolons after statements.
- A variable declaration parser may consume optional semicolons depending on its caller.

Use semicolons consistently in ordinary statements even where the parser accepts omission. Consistent formatting makes code review and generated diffs easier.

## 7.12 Expression precedence and grouping

The existing language guide lists the intended precedence families: assignment; logical OR; logical AND; bitwise operators; equality; relational comparisons; shifts; addition/subtraction; multiplication/division/remainder; casts; prefix unary; and postfix calls/indexing/member access.

A precedence table must be checked against the actual expression-parser functions and tests before it is treated as a complete formal specification. The safest teaching habit is to parenthesize mixed operations when a reader might misread the grouping.

### Exact precedence implemented by the current parser

The recursive-descent parser calls the following layers from lowest to highest precedence:

| Level (low to high) | Operators | Parser layer |
|---:|---|---|
| 1 | `||` | parse_or |
| 2 | `&&` | parse_and |
| 3 | `|` | parse_bit_or |
| 4 | `^` | parse_bit_xor |
| 5 | `&` | parse_bit_and |
| 6 | `==`, `!=` | parse_eq |
| 7 | `<`, `<=`, `>`, `>=` | parse_cmp |
| 8 | `<<`, `>>` | parse_shift |
| 9 | `+`, `-` | parse_add |
| 10 | `*`, `/`, `%` | parse_mul |
| 11 | `as` cast | parse_cast |
| 12 | unary `-`, `!`, `~`, `*`, `&`, contextual `await` | parse_unary |
| 13 | calls, indexing, member/path access | parse_postfix |

Operators at the same binary layer are parsed in a left-associative loop. Parentheses are handled in primary expressions and can override the default grouping.

Assignment is parsed by parse_assign_or_expr after an expression has been parsed; it is a statement-level construct in this parser, not another binary-expression precedence layer. The parser accepts `=`, `+=`, `-=`, `*=`, and `/=` there. Although the lexer recognizes `%=`, this parser branch does not accept it as a compound assignment.

The question-mark character is a token in the lexer, but the expression-parser path inspected for this edition does not establish a ternary conditional operator. Do not write `condition ? a : b` as supported AKSUM syntax without a parser implementation and regression test.


~~~aksum
var first = a + b * c;
var second = (a + b) * c;
var is_valid = (count > 0) && (count < limit);
~~~

Do not assume that an operator recognized by the lexer is legal in every expression position. The parser and semantic analyzer decide which token combinations form valid expressions and which operand types are compatible.

## 7.13 Control-flow debugging workflow

When a conditional or loop behaves unexpectedly, debug in stages:

1. Run aksum check file.ኣክ to catch parsing and semantic errors.
2. Run the token dump if a keyword or operator may have been misread.
3. Run the AST dump if the token stream is correct but grouping is surprising.
4. Reduce the condition to a single comparison.
5. Add one branch or loop clause at a time.
6. Test both the branch taken and branch not taken.
7. Test zero iterations, one iteration, and the boundary iteration.
8. Test break and continue paths independently.
9. Record the compiler version and exact source used.

### Implementation files for this chapter

- c-compiler/src/parser.c — parse_statement, parse_for_stmt, parse_switch_stmt, and expression parser.
- c-compiler/include/ast.h — AST_IF, AST_WHILE, AST_FOR, AST_FOR_IN, AST_SWITCH, AST_BREAK, AST_CONTINUE, and AST_DEFER.
- c-compiler/src/semantic.c — semantic validation of control-flow constructs.
- c-compiler/tests/test_compiler.c — regression and end-to-end tests.
