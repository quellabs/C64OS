/* Hints for clang's static analyser (build.ps1 runs it through
 * tools/analyze.py). The analyser looks at one file at a time, so it
 * cannot see what holds across files: that pointer_check never returns
 * for address 0, that a method always has an owner. ANALYZER_ASSUME(cond)
 * states such a fact where the code relies on it, with a comment saying
 * why it holds. It is no check: the compiled code is the same with or
 * without it, and cond is never evaluated outside the analyser. */
#ifndef SIXTYFOUR_ANALYZER_H
#define SIXTYFOUR_ANALYZER_H

#ifdef __clang_analyzer__
#define ANALYZER_ASSUME(cond) ((cond) ? (void)0 : __builtin_unreachable())
#else
#define ANALYZER_ASSUME(cond) ((void)sizeof(cond))
#endif

#endif
