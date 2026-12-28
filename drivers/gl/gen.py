#!/usr/bin/env python3
# MPL-2.0: https://mozilla.org/MPL/2.0/
"""calls.def -> calls_ops.h (numbers, version, names), calls_client.h (encoder), calls_server.h (decoder).
Usage: gen.py calls.def outdir"""
import re, sys, zlib

text = open(sys.argv[1]).read()
calls = []
for line in text.splitlines():
    line = line.split('#')[0].strip()
    if not line:
        continue
    m = re.match(r'(void|int) (\w+)\((.*)\)((?:\s*@\w+)*)$', line)
    assert m, line
    ret, name, args, flags = m.groups()
    parsed = []
    for arg in filter(None, (a.strip() for a in args.split(','))):
        a = re.match(r'(int|float|double) (\w+)(?:\[(.+)\])?$', arg)
        assert a, line
        parsed.append(a.groups())
    flags = set(flags.split())
    assert all(a[2] is None for a in parsed[:-1]), 'only the last argument may be an array: ' + line
    calls.append((ret, name, parsed, flags))

WORDS = {'int': 1, 'float': 1, 'double': 2}
CTYPE = {'int': 'uint32_t', 'float': 'float', 'double': 'double'}
PUT = {'int': 'p[k++] = GW_W(%s);', 'float': 'p[k++] = gw_float(%s);', 'double': 'gw_double(p + k, %s); k += 2;'}
GET = {'int': 'R(%d)', 'float': 'RF(%d)', 'double': 'RD(%d)'}
out = sys.argv[2]

with open(out + '/calls_ops.h', 'w') as f:
    f.write('/* Made by gen.py from calls.def. */\n#define GW_VERSION 0x%08xu\nenum { OP_PAD' % zlib.crc32(text.encode()))
    f.write(''.join(', OP_' + c[1] for c in calls) + ', OP_COUNT };\n')
    f.write('#define GW_GL_NAMES(X) ' + ' '.join('X(%s)' % c[1] for c in calls if '@own' not in c[3]) + '\n')

with open(out + '/calls_client.h', 'w') as f:
    f.write('/* Made by gen.py from calls.def. */\n')
    for ret, name, args, flags in calls:
        if '@raw' in flags:
            continue
        fixed = sum(WORDS[a[0]] for a in args if a[2] is None)
        array = args[-1] if args and args[-1][2] else None
        params = ''.join(', %s%s' % ('const void *' if a[2] else CTYPE[a[0]] + ' ', a[1]) for a in args)
        f.write('static inline %s gw_%s(struct gw *g%s)\n{\n' % ('uint32_t' if ret == 'int' else 'void', name, params))
        words = '1 + %d' % fixed
        if array:
            f.write('    const unsigned count = %s;\n' % array[2])
            words += ' + count * %d' % WORDS[array[0]]
        f.write('    uint32_t *p = gw_begin(g, OP_%s, %s);\n    unsigned k = 1;\n\n' % (name, words))
        for kind, arg, count in args:
            if count:
                f.write('    for (unsigned i = 0; i < count; i++) { %s }\n' % (PUT[kind] % ('((const %s *)%s)[i]' % (CTYPE[kind], arg))))
            else:
                f.write('    %s\n' % (PUT[kind] % arg))
        f.write('    (void)p, (void)k;\n    gw_end(g);\n')
        if ret == 'int' or '@sync' in flags:
            f.write('    gw_wait(g);\n')
        if ret == 'int':
            f.write('    return gw_reply(g, 0);\n')
        f.write('}\n\n')

with open(out + '/calls_server.h', 'w') as f:
    f.write('/* Made by gen.py from calls.def: the body of the switch over the call number. p is the record, words its length. */\n')
    for ret, name, args, flags in calls:
        fixed = 1 + sum(WORDS[a[0]] for a in args if a[2] is None)
        array = args[-1] if args and args[-1][2] else None
        f.write('case OP_%s:\n' % name)
        if '@raw' not in flags:
            f.write('    if (words %s %d) goto bad;\n' % ('<' if array else '!=', fixed))
        if '@server' in flags or '@own' in flags:
            f.write('    op_%s(p, words);\n    break;\n' % name)
            continue
        got, k = [], 1
        for kind, arg, count in args:
            if count:
                w = WORDS[kind]
                f.write('    {\n    const unsigned n = (words - %d) / %d;\n    %s %s[n + 16];\n\n    memset(%s, 0, sizeof(%s));\n'
                        '    for (unsigned i = 0; i < n; i++) %s[i] = %s;\n' % (fixed, w, kind, arg, arg, arg, arg, (GET[kind] % 0).replace('(0)', '(%d + i * %d)' % (fixed, w))))
                got.append(arg)
            else:
                got.append(GET[kind] % k)
                k += WORDS[kind]
        call = 'gl.%s(%s)' % (name, ', '.join(got))
        f.write('    %s;\n' % ('reply(0, %s)' % call if ret == 'int' else call))
        if array:
            f.write('    }\n')
        f.write('    break;\n')
