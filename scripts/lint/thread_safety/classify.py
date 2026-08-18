"""What a C++ declaration MEANS: one cursor in, one code or None out.

THE MODULE WITH THE CHURN AHEAD OF IT. Every review pass over this checker so
far has landed here - three of G2b-C0a's eleven defects were outright
classification errors (const arriving through a type alias, a namespace-scope
reference to a const object, the members of an anonymous union) - and every
future one will. So it is the module with no filesystem, no subprocess and no
report in it: `verdict(cursor)` can be called on a snippet parsed in memory,
which is what makes its answers ENUMERABLE. check_thread_safety_units.py is
that enumeration, one row per construct.

WHAT IT ACCEPTS (returns None for), and it refuses everything else:

  constexpr              a compile-time constant. Not state.
  a const object
  initialised before
  main                   namespace scope or class static, const-qualified.
                         Read-only, and initialised before any worker exists.
                         The question is put to the CANONICAL type, so an alias
                         that carries the const (`using Row = const double[3]`)
                         counts as the const it is; arrays and references are
                         unwrapped, because an array's const sits on the
                         element and a reference cannot be rebound. A POINTER
                         is not unwrapped and must not be: `const double *p` is
                         a writable pointer to a const double, and the pointer
                         is the shared thing a worker can move.
  a per-call local       nobody's but the caller's.
  a declaration that
  is not an object       a class template argument deduction guide is exposed
                         as an unmodelled declaration with a name, like a
                         variable template - but its TYPE is a function type,
                         and it declares no storage at all.

The allowlist is not consulted here: whether an object has a written reason to
be excused is `report`'s question, asked of a code this module produced.
"""

from __future__ import annotations

from .environment import ci

FUNCTION_SCOPES = {
    ci.CursorKind.FUNCTION_DECL,
    ci.CursorKind.CXX_METHOD,
    ci.CursorKind.FUNCTION_TEMPLATE,
    ci.CursorKind.CONSTRUCTOR,
    ci.CursorKind.DESTRUCTOR,
    ci.CursorKind.CONVERSION_FUNCTION,
    ci.CursorKind.LAMBDA_EXPR,
}
CLASS_SCOPES = {
    ci.CursorKind.STRUCT_DECL,
    ci.CursorKind.CLASS_DECL,
    ci.CursorKind.UNION_DECL,
    ci.CursorKind.CLASS_TEMPLATE,
    ci.CursorKind.CLASS_TEMPLATE_PARTIAL_SPECIALIZATION,
}
NAMESPACE_SCOPES = {
    ci.CursorKind.TRANSLATION_UNIT,
    ci.CursorKind.NAMESPACE,
    # `extern "C" { ... }`. It has its own cursor kind, and leaving it out was a
    # defect with two faces: an `extern "C"` global was refused for the wrong
    # reason ("scope this checker could not classify", which sends the reader
    # hunting for something exotic), and an `extern "C"` CONST global - a
    # read-only object initialised before main, which this checker's own rules
    # accept - was refused too.
    ci.CursorKind.LINKAGE_SPEC,
    # A declaration context libclang does not model. Nothing observed here today
    # reports one as its semantic parent, but a variable inside one would be
    # shared, and "namespace" and "class" are treated alike below - so this is
    # the reading that cannot turn an unmodelled context into a wrong answer.
    ci.CursorKind.UNEXPOSED_DECL,
}
# TWO CAPS ON WALKS THAT COULD OTHERWISE RUN AWAY, and both CHANGE AN ANSWER
# when they bite, which is why they are named here rather than spelled as
# literals at their loops. Neither can turn a refusal into an acceptance: past
# the cap a declaration the checker would have accepted is refused instead
# (`unclassifiable-decl` for the tokens, `anonymous-union-member` for the
# nesting), so what they cost is a false positive on code no engine has, and
# what they buy is a bound on work driven by the source rather than by this
# file. Both boundaries are measured, pinned by rows in
# check_thread_safety_units.py, and written up in docs/edge_cases.txt. A THIRD
# code for "the cap bit" was considered and refused: it would be interface
# bought to describe a construct nobody writes.
#
# The token cap is on the LEADING tokens of a declaration, counted until its own
# name appears: nine template parameters fit, ten do not.
MAX_LEADING_TOKENS = 32
# The nesting cap is on anonymous records climbed while looking for the scope a
# field's name is really injected into: fifteen fit, sixteen do not.
MAX_RECORD_NESTING = 16
ARRAY_KINDS = {
    ci.TypeKind.CONSTANTARRAY,
    ci.TypeKind.INCOMPLETEARRAY,
    ci.TypeKind.VARIABLEARRAY,
    ci.TypeKind.DEPENDENTSIZEDARRAY,
}
REFERENCE_KINDS = {
    ci.TypeKind.LVALUEREFERENCE,
    ci.TypeKind.RVALUEREFERENCE,
}
# A DECLARATION OF ONE OF THESE TYPES IS NOT AN OBJECT AT ALL, which is the only
# question that separates a deduction guide from the two unmodelled declarations
# beside it - see `verdict`.
FUNCTION_TYPE_KINDS = {
    ci.TypeKind.FUNCTIONPROTO,
    ci.TypeKind.FUNCTIONNOPROTO,
}


def is_injecting_record(cursor: ci.Cursor | None) -> bool:
    """Does this record put its members into the scope AROUND it?"""
    if cursor is None:
        return False
    return bool(ci.conf.lib.clang_Cursor_isAnonymousRecordDecl(cursor))


def object_type_is_const(cursor: ci.Cursor) -> bool:
    """Is the OBJECT const, rather than something it points at?

    `const double *p` is a writable pointer to a const double, and the pointer
    is the shared thing a worker can move; clang answers that directly - the
    type `const double *` is not const-qualified. A POINTER IS THEREFORE NEVER
    UNWRAPPED. Two shapes are, because for them the answer is the opposite:

      * AN ARRAY carries the qualifier on its ELEMENT, so as written,
        `const int t[3]` has an array type that reports itself unqualified;
      * A REFERENCE cannot be rebound. `const std::vector<double> &kRef` is the
        same read-only thing as the object it names - the pointer's escape
        route does not exist - and the object it binds to is classified on its
        own account anyway. A reference to a NON-const is still refused, which
        is what the unwrap has to preserve.

    SO THE TEST IS ASKED AT EVERY LEVEL, not only at the bottom, and that is not
    belt-and-braces: canonicalising an array HOISTS the element's qualifiers
    onto the array itself, so the canonical form of `const T[2]` is a const
    array of unqualified T - the mirror image of the shape the unwrap was
    written for. Unwrapping first and asking last therefore rejected every
    `const Foo kTable[] = {...}` in the engine, seven of them in scenario_io.cpp
    alone. Asking on the way down is right under both spellings.

    AND THE QUESTION IS PUT TO THE CANONICAL TYPE, because libclang's const test
    is QualType::isLocalConstQualified: it does not look through sugar, so
    `typedef const int cint; cint kX = 7;` reports itself unqualified and was
    refused as shared mutable state. The direction of that was safe - local
    const implies canonical const, so nothing was ever wrongly accepted - but it
    refused ordinary read-only C++ while advising the author to write the
    `const` they had already written. The array unwrap was a partial workaround
    for this same root cause and did not help a typedef'd array; canonicalising
    settles both, and the unwrap keeps its own reason (an array's const still
    sits on the element after canonicalisation).
    """
    t = cursor.type.get_canonical()
    # An exhaustion guard rather than a cap that changes answers, and the
    # difference is measurable: canonicalisation hoists a const element's
    # qualifier to the top, so any type deep enough to exhaust this loop (an
    # 18-dimensional array) is one whose answer is False before any unwrapping.
    for _ in range(16):
        if t.is_const_qualified():
            return True
        if t.kind in REFERENCE_KINDS:
            t = t.get_pointee().get_canonical()
        elif t.kind in ARRAY_KINDS:
            t = t.get_array_element_type().get_canonical()
        else:
            return False
    return False


def declaration_keywords(cursor: ci.Cursor) -> tuple[set[str], bool]:
    """The keyword tokens leading a declaration, and whether they are TRUSTWORTHY.

    Used for one question only - `constexpr`, which libclang does not expose for
    a variable. Tokens are exact source tokens, so a keyword cannot be anything
    but itself... unless the declaration came out of a MACRO, where the extent's
    tokens are the macro's invocation and have nothing to do with the
    declaration they produced. That is detectable without parsing anything: a
    declaration whose own name is not among its tokens is not being described by
    them. Such a declaration is reported as unclassified rather than accepted,
    which is the safe direction - a macro-generated `constexpr` is refused (and
    can be allowlisted), a macro-generated shared buffer is not accepted.
    """
    words: set[str] = set()
    saw_name = False
    for index, token in enumerate(cursor.get_tokens()):
        if index > MAX_LEADING_TOKENS:
            break
        spelling = token.spelling
        if spelling == cursor.spelling:
            saw_name = True
            break
        if token.kind == ci.TokenKind.KEYWORD:
            words.add(spelling)
        elif spelling in ("=", "{", "("):
            break
    return words, saw_name


def scope_kind(kind: ci.CursorKind) -> str:
    """One declaration context, named. The only place these sets are read."""
    if kind in NAMESPACE_SCOPES:
        return "namespace"
    if kind in CLASS_SCOPES:
        return "class"
    if kind in FUNCTION_SCOPES:
        return "function"
    return "unknown"


def scope_of(cursor: ci.Cursor) -> str:
    parent = cursor.semantic_parent
    if parent is None:
        return "namespace"
    return scope_kind(parent.kind)


def injected_into(cursor: ci.Cursor) -> str:
    """For a field of an anonymous record: the scope its NAME actually lands in.

    An anonymous union or struct has no object of its own, so its members are
    names in the scope around it - and that scope can be a namespace, where they
    are shared variables. Nesting is allowed (an anonymous struct inside an
    anonymous union), so the walk climbs until it leaves the anonymous records
    behind and classifies whatever owns them.
    """
    node = cursor.semantic_parent
    for _ in range(MAX_RECORD_NESTING):
        if node is None:
            return "namespace"
        if not is_injecting_record(node):
            return scope_kind(node.kind)
        node = node.semantic_parent
    return "unknown"


def field_verdict(cursor: ci.Cursor) -> str | None:
    """The code for a non-static data member, or None when it is fine.

    Two questions, and only two. `mutable` is the member a const method may
    write, and it is refused outright. Everything else here is about a field
    that is not really a member at all - see injected_into.
    """
    if cursor.is_mutable_field():
        return "mutable-member"
    if not is_injecting_record(cursor.semantic_parent):
        return None  # an ordinary member of a named object

    where = injected_into(cursor)
    if where == "class":
        return None  # still an ordinary member, of the class around the union
    if where == "namespace":
        # A namespace-scope anonymous union MUST be `static` - the language says
        # so - which settles the storage duration without reading a keyword the
        # AST does not carry. So this is a namespace-scope object like any
        # other, and gets the same const question.
        return None if object_type_is_const(cursor) else "shared-mutable"
    return "anonymous-union-member"


def verdict(cursor: ci.Cursor) -> str | None:
    """THE CLASSIFIER. One cursor in, one code out, None when it is fine.

    Raises nothing and guesses nothing: an unclassifiable scope comes back as a
    code of its own.
    """
    if cursor.kind == ci.CursorKind.FIELD_DECL:
        return field_verdict(cursor)

    scope = scope_of(cursor)
    is_static = cursor.storage_class == ci.StorageClass.STATIC
    is_thread_local = cursor.tls_kind != ci.TLSKind.NONE

    if scope == "unknown":
        return "unclassifiable-scope"

    # Per-call state: a plain local. Nothing shares it.
    if scope == "function" and not is_static and not is_thread_local:
        return None

    keywords, tokens_trustworthy = declaration_keywords(cursor)
    if "constexpr" in keywords and tokens_trustworthy:
        return None  # a compile-time constant is not state

    if is_thread_local:
        return "thread-local"

    # A DECLARATION LIBCLANG DOES NOT MODEL, and the reason this branch is here
    # rather than nowhere: a variable template and a structured binding are both
    # exposed as a bare UNEXPOSED_DECL with no type, so the const test below
    # cannot be asked of them - and a checker that walked past them reported
    # `template <typename T> std::vector<T> g_pool;` at namespace scope as a
    # clean tree. That is the exact failure this checker exists to refuse, and
    # it is refused the same way as an unclassifiable scope.
    #
    # It sits AFTER constexpr and thread_local because those two questions can
    # be answered for such a declaration - the tokens are the declaration's own
    # (`template < typename T > constexpr T kPi`), and clang reports storage
    # duration for the decomposition of a structured binding - and BEFORE the
    # const tests, which cannot be.
    #
    # FOUR SHAPES LAND ON THIS ONE CURSOR KIND AND ONE OF THEM IS NOT AN OBJECT.
    # A CLASS TEMPLATE ARGUMENT DEDUCTION GUIDE - `S(int) -> S<int>;` - is
    # exposed as a bare unexposed declaration carrying a name, exactly like the
    # two above, and was refused as shared mutable state: a finding advising the
    # author to make an object const, for a declaration that declares no object
    # and has no storage of any kind. The TYPE tells them apart, which is an
    # exact question rather than a sniff at the name: a deduction guide's cursor
    # has a FUNCTION type, a variable template's type is INVALID, a structured
    # binding's decomposition is AUTO, and the names inside that decomposition
    # carry the concrete element type (INT for `auto [a, b] = P{1, 2};`). Only
    # the guide is a function, and nothing else in reach is BOTH an unexposed
    # declaration and function-typed - an explicit instantiation and an
    # `extern template` are records or functions, a friend function is a
    # FRIEND_DECL, and an `extern "C"` function is a FUNCTION_DECL - so the test
    # cannot accept anything the checker means to refuse.
    if cursor.kind == ci.CursorKind.UNEXPOSED_DECL:
        if cursor.type.kind in FUNCTION_TYPE_KINDS:
            return None  # not an object: a deduction guide declares no state
        return "unclassifiable-decl"

    if scope in ("namespace", "class"):
        if object_type_is_const(cursor):
            return None  # read-only, and initialised before any worker exists
        return "shared-mutable"

    # A function-local static, const or not.
    return (
        "function-local-static-const"
        if object_type_is_const(cursor)
        else "function-local-static"
    )
