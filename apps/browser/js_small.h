/* What keeps the engine small on the chip, as a package has little room: see "Size" in
 * js_engine.md. It holds for everything behind it in a file.
 *
 * The options besides -Os are those that made the code smaller when they were tried one by one. */
#pragma once

#ifdef __XTENSA__
#define JS_PRAGMA(...) _Pragma(#__VA_ARGS__)
#define JS_SMALL                                                                                   \
    JS_PRAGMA(GCC optimize("Os", "no-move-loop-invariants", "no-cse-follow-jumps",                 \
                           "no-tree-dominator-opts", "no-caller-saves", "no-tree-sra",             \
                           "no-jump-tables", "ipa-pta"))
#else
#define JS_SMALL
#endif

JS_SMALL
