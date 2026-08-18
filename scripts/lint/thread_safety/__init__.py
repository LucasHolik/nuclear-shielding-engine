"""The thread-safety checker, cut into the five things that change separately.

The command is scripts/lint/check_thread_safety.py; it wires these together and
does nothing else. What each module owns is ONE REASON TO CHANGE:

  environment  the clang toolchain. Is libclang importable, what version is it,
               where are its builtin headers, do the library and the headers
               agree. Changes when clang changes or a host puts headers
               somewhere new. Knows nothing about C++ declarations and nothing
               about the engine.
  rules        thread_safety_rules.txt: the allowlist and the [unscanned]
               declarations. Changes when the FILE FORMAT changes.
  classify     what a C++ declaration MEANS - one cursor in, one code or None
               out. THE MODULE WITH THE CHURN AHEAD OF IT: every review pass so
               far has landed here. It is callable on one declaration with no
               filesystem and no subprocess behind it, which is what makes its
               answers enumerable - check_thread_safety_units.py is that
               enumeration.
  scan         how the code is REACHED: enumeration, the walk, the include
               audit, coverage, skipped regions, the worker pool. Changes when
               the tree's layout does, or when a new way to hide a file turns
               up. All three of G2b-C0b's holes lived here.
  report       findings against the rules, and the rendering. Changes when the
               wording changes, which is often - which is exactly why nothing
               asserts against it.

`result` is the sixth file and it is not a sixth seam: it is the vocabulary the
other five speak - the codes, the entry, the refusal - and it has no reason to
change of its own. Putting it inside any one of them would make the other four
depend on that module for a reason that has nothing to do with what it owns.

DELIBERATELY NOT A PLUGIN SEAM. Open/Closed here means teaching the checker a
new construct must not require editing `scan` or `report`; it does not mean a
registration API. A checker's rule set is a closed enumeration read out of one
file, and an abstraction with exactly one implementation is the cost without
the benefit.
"""
