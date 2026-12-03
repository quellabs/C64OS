#!/usr/bin/env python3
"""
Checks C sources against the code style rules in CLAUDE.md that the compiler
and cppcheck don't cover. Run by build.ps1 before compiling.

    python tools/check-style.py src

Prints one line per violation (file:line: message) and exits with 1 if any.

Rules checked (numbers as in CLAUDE.md):
  1  every if / else / for / while / do body is a { } block
  2  an opening brace is never on a line of its own: it ends the line of the
     function definition (or statement) it belongs to
"""
import os
import re
import sys

KEYWORD_PAREN = re.compile(r'\b(if|for|while)\s*\(')
KEYWORD_BARE  = re.compile(r'\b(else|do)\b')


def code_of(line, in_comment):
    """Returns (line with comments removed and literals blanked, in_comment)."""
    out, i, n = [], 0, len(line)
    while i < n:
        if in_comment:
            j = line.find('*/', i)
            if j < 0:
                return ''.join(out), True
            i, in_comment = j + 2, False
            out.append(' ')
            continue
        if line.startswith('//', i):
            break
        if line.startswith('/*', i):
            in_comment = True
            i += 2
            continue
        c = line[i]
        if c in '"\'':
            j = i + 1
            while j < n and line[j] != c:
                j += 2 if line[j] == '\\' else 1
            out.append(c + ' ' * max(0, j - i - 1) + c)
            i = j + 1
            continue
        out.append(c)
        i += 1
    return ''.join(out), in_comment


def check_braces(path, lines):
    code, in_comment = [], False
    for line in lines:
        c, in_comment = code_of(line, in_comment)
        code.append(c)

    problems = []
    for i, c in enumerate(code):
        # if / for / while: whatever follows the closing ')' of the condition
        # (which may be on a later line) must open a block. "while (...);"
        # ending a do-while is fine.
        for m in KEYWORD_PAREN.finditer(c):
            depth, j, k, rest = 0, i, m.end() - 1, None
            while rest is None and j < len(code):
                line = code[j]
                while k < len(line):
                    if line[k] == '(':
                        depth += 1
                    elif line[k] == ')':
                        depth -= 1
                        if depth == 0:
                            rest = line[k + 1:].strip()
                            break
                    k += 1
                if rest is None:
                    j, k = j + 1, 0
            while rest == '' and j + 1 < len(code):     # body on a later line
                j += 1
                rest = code[j].strip()
            if rest is not None and not rest.startswith('{') and not rest.startswith(';'):
                problems.append((i + 1, "'%s' body must be a { } block" % m.group(1)))
        # else / do: must be followed by '{' (or by 'if' for else if).
        for m in KEYWORD_BARE.finditer(c):
            rest = c[m.end():].strip()
            j = i
            while rest == '' and j + 1 < len(code):
                j += 1
                rest = code[j].strip()
            if not rest.startswith('{') and not (m.group(1) == 'else' and re.match(r'if\b', rest)):
                problems.append((i + 1, "'%s' body must be a { } block" % m.group(1)))
        # Rule 2: '{' belongs at the end of the line before it.
        if c.strip() == '{':
            problems.append((i + 1, "'{' must go at the end of the previous line, not on its own"))
    return ['%s:%d: %s' % (path, line, msg) for line, msg in problems]


def main():
    roots = sys.argv[1:] or ['src']
    problems = []
    for root in roots:
        for directory, _, files in os.walk(root):
            for name in sorted(files):
                if name.endswith(('.c', '.h')):
                    path = os.path.join(directory, name)
                    with open(path, encoding='utf-8') as f:
                        problems += check_braces(path, f.read().split('\n'))
    for p in problems:
        print(p)
    if problems:
        print('%d style problem(s), see CLAUDE.md' % len(problems))
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
