#!/usr/bin/env python3
# MPL-2.0: https://mozilla.org/MPL/2.0/
"""The function tables of minigl.c, in the order programs expect, made at build time.

Usage: gen_minigl.py <interfaces/minigl.h of the installed MiniGL SDK> minigl.c out.h client.h calls_client.h
Writes out.h (for minigl.c) and minigl_index.h beside it (for the test program).

The order of the functions of the two interfaces is read from the header of the MiniGL development files on the
build machine; nothing of that header is kept in this repository. For each function, in that order:
  - mgl_<Name> written by hand in minigl.c is taken;
  - else gw_<Name without GL> of the ring client with as many arguments gets a forwarder made here;
  - else a stand-in that reports its name once (IExec->DebugPrintF) and returns 0.
Prints what is forwarded and what is missing."""
import re, sys

header, source, out = open(sys.argv[1], encoding='latin1').read(), open(sys.argv[2]).read(), sys.argv[3]
source += open(sys.argv[2].rsplit('/', 1)[0] + '/glu.h').read()     # the part of minigl.c that is GLU
client = ''.join(open(p).read() for p in sys.argv[4:])

hand = set(re.findall(r'^[^;=\n]*?\bmgl_(\w+)\(', source, re.M))
ring = {name: len([a for a in args.split(',') if a.strip()])        # how many arguments after g
        for name, args in re.findall(r'^static inline [\w \*]*\bgw_(\w+)\(struct gw \*g(?=[,)])([^)]*)\)', client, re.M)}
OTHER = {'LockArrays': 'LockArraysEXT', 'UnlockArrays': 'UnlockArraysEXT'}


def kind(text):
    """The C type of an argument or a result, as far as the calling convention cares."""
    t = re.sub(r'\b(const|CONST|struct|unsigned|signed)\b', ' ', text)
    if '*' in t or '(' in t or re.search(r'\b(APTR|STRPTR|CONST_STRPTR|\w+Callback|_GLUfuncptr)\b', t):
        return 'void *'
    if re.search(r'\b(GLfloat|GLclampf|float|FLOAT)\b', t):
        return 'float'
    if re.search(r'\b(GLdouble|GLclampd|double|DOUBLE)\b', t):
        return 'double'
    return 'void' if t.split() == ['void'] or t.split() == ['VOID'] else 'uint32_t'


body, tables, made, missing = [], [], [], []
for iface, members in re.findall(r'struct (\w+IFace)\s*\{(.*?)\n\};', header, re.S):
    names = []
    for ret, name, args in re.findall(r'^\s*(.*?)\s*APICALL\s*\(\*(\w+)\)\s*\((.*)\);', members, re.M):
        args = [a.strip() for a in args.split(',')][1:]          # without Self
        if name in ('Obtain', 'Release'):
            names.append(name.lower())
        elif name in ('Expunge', 'Clone'):
            names.append('0')
        elif name in hand:
            names.append('mgl_' + name)
        else:
            target = OTHER.get(name[2:], name[2:]) if name.startswith('GL') else None
            fn = 'mgl_%s' % name
            if target in ring and ring[target] == len(args) and '...' not in args:
                kinds = [kind(re.sub(r'\w+$', '', a) if not a.endswith('*') else a) for a in args]
                params = ''.join(', %s a%d' % (k, i) for i, k in enumerate(kinds))
                call = 'gw_%s(&cx.g%s)' % (target, ''.join(', a%d' % i for i in range(len(args))))
                r = kind(ret)
                body.append('static %s %s(void *self%s) { (void)self; %s%s; }\n' % (r, fn, params, '' if r == 'void' else 'return ', call))
                made.append(name)
            else:
                body.append('static uint32_t %s(void) { missing(%d, "%s"); return 0; }\n' % (fn, len(missing), name))
                missing.append(name)
            names.append(fn)
    tables.append((iface, names))

# where each function sits in its interface, for the test program (it has no MiniGL header to go by either)
order = {iface: re.findall(r'APICALL\s*\(\*(\w+)\)', members) for iface, members in re.findall(r'struct (\w+IFace)\s*\{(.*?)\n\};', header, re.S)}
with open(out, 'w') as f:
    f.write('/* Made by gen_minigl.py at build time: not kept. */\n#define MISSING %d\n' % max(1, len(missing)))
    f.write('static void missing(unsigned index, const char *name);\n')
    f.write(''.join(body))
    # The logging build counts every call of the context's functions: each entry of its table is a few instructions
    # that add one to the function's counter and go on to the function (r11 and r12 are free at a function's start).
    ctx = dict(tables)['GLContextIFace']
    members = order['GLContextIFace']
    f.write('#if MINIGL_LOG\n#define COUNTED %d\nstatic uint32_t counts[COUNTED] __attribute__((used));\n' % len(ctx))
    f.write('static const char *const counted[COUNTED] = { %s };\n' % ', '.join('"%s"' % n for n in members))
    f.write('static const APTR plain[] __attribute__((used)) = { %s };\n' % ', '.join('(APTR)' + n for n in ctx))
    f.write('__asm__(".text\\n"\n')
    for i, n in enumerate(ctx):
        if n.startswith('mgl_'):
            f.write('    "counted_%d: lis 11,counts+%d@ha\\n lwz 12,counts+%d@l(11)\\n addi 12,12,1\\n stw 12,counts+%d@l(11)\\n b %s\\n"\n' % (i, 4 * i, 4 * i, 4 * i, n))
    f.write(');\n')
    f.write(''.join('void counted_%d(void);\n' % i for i, n in enumerate(ctx) if n.startswith('mgl_')))
    f.write('static const APTR GLContextIFace_vectors[] = { %s, (APTR)-1 };\n#else\n' %
            ', '.join('(APTR)' + ('counted_%d' % i if n.startswith('mgl_') else n) for i, n in enumerate(ctx)))
    f.write('static const APTR GLContextIFace_vectors[] = { %s, (APTR)-1 };\n#endif\n' % ', '.join('(APTR)' + n for n in ctx))
    f.write('static const APTR MiniGLIFace_vectors[] = { %s, (APTR)-1 };\n' % ', '.join('(APTR)' + n for n in dict(tables)['MiniGLIFace']))
# where each function sits, for the test program
with open(out.rsplit('/', 1)[0] + '/minigl_index.h', 'w') as f:
    f.write('/* Made by gen_minigl.py at build time: not kept. */\nenum {\n')
    f.write(''.join('    %s_%s = %d,\n' % ('LIB' if iface == 'MiniGLIFace' else 'CTX', n, i) for iface, names in order.items() for i, n in enumerate(names)))
    f.write('};\n')
print('%d functions by hand, %d forwarded to the ring, %d missing: %s' %
      (sum(n.startswith('mgl_') for _, t in tables for n in t) - len(made) - len(missing), len(made), len(missing), ' '.join(missing)), file=sys.stderr)
assert [t[0] for t in tables] == ['MiniGLIFace', 'GLContextIFace'], 'the header has other interfaces than expected'
