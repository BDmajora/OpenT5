#!/usr/bin/env python3
"""Generate src/database/t4/t4_load_gen.inc: the World at War zone stream loaders.

Inputs: src/database/t4/t4_xasset.h (the 32-bit WaW structs, from tools/t4_structs_gen.py) and
src/database/t4/t4_zone.spec (what the struct declarations do not say: array counts, blocks, unions, custom loads).

The WaW loader (IW3 family) streams an asset depth first: the struct, then for each pointer member in declaration
order the data it points at (when the slot holds 0xFFFFFFFF / 0xFFFFFFFE), then that data's own pointers. Embedded
structs and arrays of structs are walked the same way. Every generated Load_<S>(z, p, n) handles the pointers of n
consecutive S already read from the stream.

Spec lines (# comments):
  order <Struct> <member>...   these members stream first, in this order (the rest follow in declaration order)
  <Struct>.<member>[.<arm>] key value ...   per pointer member (or union arm of an embedded union)
      count <C++ expr>    element count (default 1); `p` is the current struct, `cur_<S>` the enclosing ones
      block <n>           push stream block n around the data (default: stay in the current block)
      align <n>           allocation alignment (default: natural 32-bit alignment of the element)
      kind data|string|asset|shared|skip|custom|namestub
                          default: char -> string, asset struct -> asset, other -> data. shared = alias semantics
                          without the asset TEMP push. skip = never streamed. custom = call Custom_<Struct>_<member>
                          namestub = points at a 4-byte stand-in holding only the name string
                          none = left alone here (another member's custom loader streams it)
  <Struct>.@<Type> key value ...   the same, for every pointer to <Type> in <Struct> (a member's own line wins)
      when <C++ expr>     a union arm: streamed only when the expression is true
      elemcount <expr>    for a pointer to pointers: each inner element's count (default 1)
  asset <TypeEnum> <Struct> <name expr>   an asset type, its struct and its name (expr of `p`)
  headblock <Struct> <block>   the asset struct streams into this block instead of TEMP (WaW keeps a few there)
"""
import re, sys, os

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
HDR = os.path.join(ROOT, 'src/database/t4/t4_xasset.h')
SPEC = os.path.join(ROOT, 'src/database/t4/t4_zone.spec')
OUT = os.path.join(ROOT, 'src/database/t4/t4_load_gen.inc')

SCALARS = {
    'char': 1, 'bool': 1, 'int8_t': 1, 'uint8_t': 1, 'signed char': 1, 'unsigned char': 1,
    'int16_t': 2, 'uint16_t': 2, 'short': 2, 'unsigned short': 2,
    'int': 4, 'unsigned int': 4, 'int32_t': 4, 'uint32_t': 4, 'float': 4, 'long': 4, 'unsigned long': 4,
    'int64_t': 8, 'uint64_t': 8, 'double': 8, 'void': 1,
}

# ---------------------------------------------------------------- header
text = open(HDR).read()
structs = {}  # name -> {'kind': struct|union, 'members': [(type, name, dims)], 'align': n}
enums = set(re.findall(r'^\tenum (\w+)', text, re.M))
cur = None
for line in text.split('\n'):
    code = line.split('//')[0].rstrip()
    m = re.match(r'^\t(struct|union)\s+(?:alignas\((\d+)\)\s+)?(\w+)\s*$', code)
    if m:
        cur = {'kind': m.group(1), 'members': [], 'align': int(m.group(2) or 0)}
        structs[m.group(3)] = cur
        continue
    if code.startswith('\t};'):
        cur = None
        continue
    if cur is None:
        continue
    s = code.strip()
    if not s.endswith(';') or ':' in s.replace('::', ''):
        if ':' in s:  # bitfield: scalar
            cur['members'].append(('uint64_t', s.split()[1], []))
        continue
    s = s[:-1].strip()
    m = re.match(r'^(.*?)([A-Za-z_]\w*)\s*((?:\[\w+\])*)$', s)
    typ, name, dims = m.group(1).strip(), m.group(2), re.findall(r'\[(\w+)\]', m.group(3))
    typ = typ.replace('const ', '').strip()
    cur['members'].append((typ, name, dims))


def ptr_inner(t):
    m = re.match(r'^T4Ptr<(.*)>$', t)
    return m.group(1).strip() if m else None


def base_of(t):
    """element type without array suffix: 'float[3]' -> ('float', ['3'])"""
    m = re.match(r'^(.*?)((?:\[\w+\])*)$', t)
    return m.group(1).strip().replace('const ', ''), re.findall(r'\[(\w+)\]', m.group(2))


def natural_align(t):
    t, _ = base_of(t)
    if ptr_inner(t) is not None:
        return 4
    if t in SCALARS:
        return min(SCALARS[t], 8)
    if t in enums:
        return 4
    if t in structs:
        st = structs[t]
        a = max([natural_align(mt) for mt, _, _ in st['members']] or [1])
        return max(a, st['align'] or 0) if not st['align'] else st['align']
    return 4


# ---------------------------------------------------------------- spec
spec = {}     # 'S.m' or 'S.m.arm' -> dict
assets = []   # (enum, struct, nameexpr)
orders = {}   # struct -> members streamed first, in this order
headblock = {}  # asset struct -> block its struct goes to (default BLOCK_TEMP)
for raw in open(SPEC):
    line = raw.split('#', 1)[0].strip()
    if not line:
        continue
    if line.startswith('order '):
        _, st, *ms = line.split()
        orders[st] = ms
        continue
    if line.startswith('headblock '):
        _, st, blk = line.split()
        headblock[st] = blk
        continue
    if line.startswith('asset '):
        _, enum, st, expr = line.split(None, 3)
        assets.append((enum, st, expr))
        continue
    key, rest = line.split(None, 1)
    d = spec.setdefault(key, {})
    # key value pairs; values may contain spaces up to the next known keyword
    toks = re.split(r'\s+(?=(?:count|block|align|kind|when|elemcount)\s)', ' ' + rest)
    for tok in toks:
        tok = tok.strip()
        if not tok:
            continue
        k, v = tok.split(None, 1)
        d[k] = v.strip()
used_spec = set()

# Default allocation alignments from the Black Ops loader (db_load.cpp, the WaW loader's direct descendant): each
# `var<S>-><m> = AllocLoad_<helper>()` names the member's alignment through the helper.
BO1_HELPERS = {'FxElemVisStateSample': 4, 'GfxPackedVertex0': 16, 'itemDef_t': 8, 'raw_byte': 1, 'raw_uint128': 128,
               'snd_align_char': 2048, 'XBlendInfo': 2}
bo1_align = {}
_fn = None
for _line in open(os.path.join(ROOT, 'src/database/db_load.cpp'), encoding='latin-1'):
    _m = re.search(r'var(\w+)->(\w+)(?:\[\w+\])?\s*=\s*\([^)]*\)\s*AllocLoad_(\w+)\(\)', _line)
    if _m and _m.group(3) in BO1_HELPERS:
        bo1_align[f'{_m.group(1)}.{_m.group(2)}'] = BO1_HELPERS[_m.group(3)]

ASSET_STRUCTS = {st for _, st, _ in assets}


def kind_of(sname, mname, elem):
    d = spec.get(f'{sname}.{mname}', {})
    if 'kind' in d:
        return d['kind']
    b, dims = base_of(elem)
    if b == 'char' and not dims and 'count' not in d:
        return 'string'
    if b in ASSET_STRUCTS and not dims:
        return 'asset'
    return 'data'


# which structs contain pointers (transitively)
has_ptr_cache = {}


def has_ptrs(t):
    t, _ = base_of(t)
    if ptr_inner(t) is not None:
        return True
    if t not in structs:
        return False
    if t in has_ptr_cache:
        return has_ptr_cache[t]
    has_ptr_cache[t] = False
    st = structs[t]
    r = False
    for mt, mn, _ in st['members']:
        if st['kind'] == 'union':
            continue  # a union's arms only count when the containing member selects one (spec `when`)
        if has_ptrs(mt):
            r = True
    has_ptr_cache[t] = r
    return r


def union_has_arms(sname, mname, utype):
    return any(f'{sname}.{mname}.{an}' in spec for _, an, _ in structs[utype]['members'])


# A union member with spec'd arms counts as having pointers
def member_needs(sname, mt, mn):
    b, _ = base_of(mt)
    if ptr_inner(b) is not None:
        return spec.get(f'{sname}.{mn}', {}).get('kind') != 'skip' or True
    if b in structs:
        if structs[b]['kind'] == 'union':
            return union_has_arms(sname, mn, b)
        return has_ptrs(b)
    return False


def recompute():
    changed = True
    while changed:
        changed = False
        for sn, st in structs.items():
            if st['kind'] == 'union' or has_ptr_cache.get(sn):
                continue
            if any(member_needs(sn, mt, mn) for mt, mn, _ in st['members']):
                has_ptr_cache[sn] = True
                changed = True


for sn in structs:
    has_ptrs(sn)
recompute()

out = []
emit = out.append
needed = [sn for sn, st in structs.items() if st['kind'] == 'struct' and has_ptr_cache.get(sn)]

emit('// GENERATED by tools/t4_load_gen.py from t4_xasset.h and t4_zone.spec. Do not edit by hand.')
emit('// clang-format off')
for sn in needed:
    emit(f'static void Load_{sn}(Zone &z, {sn} *p, uint32_t n);')
for sn in needed:
    emit(f'static thread_local {sn} *cur_{sn};')
emit('#include "t4_custom.inc"')
customs = []


def ptr_code(sname, mname, slot, elem, key, ind, depth=0):
    """code for one pointer slot (expression `slot` is a T4Ptr<elem>*)"""
    d = spec.get(key, {})
    if key in spec:
        used_spec.add(key)
    trule = f'{sname}.@{base_of(elem)[0]}'
    if 'kind' not in d and trule in spec:
        used_spec.add(trule)
        d = {**spec[trule], **d}
    kind = d.get('kind') or kind_of(sname, mname, elem)
    if kind == 'namestub':
        # the slot points at a 4-byte stand-in whose only field is the name (resolved by name at runtime)
        return [f'{ind}if (({slot})->v == 0xFFFFFFFFu || ({slot})->v == 0xFFFFFFFEu) {{',
                f'{ind}    uint32_t *ins = ({slot})->v == 0xFFFFFFFEu ? z.InsertPointer() : nullptr;',
                f'{ind}    uint32_t h = 0;',
                f'{ind}    T4_TRACE(z, "{key}", 1);',
                f'{ind}    T4Ptr<char> *nm = (T4Ptr<char> *)z.AllocRead(4, T4_ALIGN("{key}", 4), &h);',
                f'{ind}    ({slot})->v = h;',
                f'{ind}    if (nm) z.LoadXString(nm);',
                f'{ind}    if (ins) *ins = h;',
                f'{ind}}} else if (({slot})->v) {{',
                f'{ind}    z.ConvertOffsetToPointer(&({slot})->v);',
                f'{ind}}}']
    if kind == 'skip':
        return [f'{ind}({slot})->v = 0; // not streamed']
    if kind == 'none':
        return [f'{ind}// {key}: streamed by another member\'s custom loader']
    if kind == 'custom':
        fn = f'Custom_{sname}_{mname}'
        customs.append((fn, elem))
        return [f'{ind}{fn}(z, p, {slot});']
    if kind == 'string':
        return [f'{ind}z.LoadXString({slot});']
    b, dims = base_of(elem)
    if b == 'void' and 'count' not in d:
        return [f'{ind}if (({slot})->v) z.Fail("unspecified void pointer {key} = 0x%08x", ({slot})->v);']
    count = d.get('count', '1')
    if b == 'void':
        b, elem = 'uint8_t', 'uint8_t'
    dv = f'd{depth}'
    et = f'E{depth}'
    align = f'T4_ALIGN("{key}", {d.get("align", str(bo1_align.get(key, natural_align(elem))))})'
    block = d.get('block')
    L = []
    L.append(f'{ind}if (({slot})->v) {{')
    L.append(f'{ind}    using {et} = {elem_decl(elem)};')
    L.append(f'{ind}    if (({slot})->v == 0xFFFFFFFFu || ({slot})->v == 0xFFFFFFFEu) {{')
    if kind == 'asset':
        L.append(f'{ind}        z.Push({headblock.get(b, "BLOCK_TEMP")});')
    elif block:
        L.append(f'{ind}        z.Push({block});')
    L.append(f'{ind}        uint32_t *ins = ({slot})->v == 0xFFFFFFFEu ? z.InsertPointer() : nullptr;')
    L.append(f'{ind}        const uint32_t cnt = (uint32_t)({count if kind != "asset" else "1"});')
    L.append(f'{ind}        uint32_t h = 0;')
    L.append(f'{ind}        T4_TRACE(z, "{key}", cnt);')
    L.append(f'{ind}        {et} *{dv} = ({et} *)z.AllocRead((uint32_t)sizeof({et}) * cnt, {align}, &h);')
    L.append(f'{ind}        (void){dv}; ({slot})->v = h;')
    inner = ptr_inner(b)
    if kind == 'asset':
        L.append(f'{ind}        z.Push(BLOCK_VIRTUAL);')
    if b in structs and has_ptr_cache.get(b) and not dims:
        L.append(f'{ind}        if ({dv}) Load_{b}(z, {dv}, cnt);')
    elif inner is not None and not dims:
        ec = d.get('elemcount', '1')
        kv = f'k{depth}'
        L.append(f'{ind}        for (uint32_t {kv} = 0; {dv} && {kv} < cnt && !z.failed(); ++{kv}) {{')
        sub = ptr_code(sname, mname + '[]', f'&{dv}[{kv}]', inner, key + '[]', ind + '            ', depth + 1)
        L.extend(sub)
        L.append(f'{ind}        }}')
    if kind == 'asset':
        L.append(f'{ind}        z.Pop();')
    L.append(f'{ind}        if (ins) *ins = h;')
    if kind == 'asset' or block:
        L.append(f'{ind}        z.Pop();')
    L.append(f'{ind}    }} else {{')
    if kind in ('asset', 'shared'):
        L.append(f'{ind}        z.ConvertOffsetToAlias(&({slot})->v);')
        L.append(f'{ind}    }}')
        L.append(f'{ind}    z.RegisterAliasSlot({slot});')
        L.append(f'{ind}}}')
        return L
    else:
        L.append(f'{ind}        z.ConvertOffsetToPointer(&({slot})->v);')
    L.append(f'{ind}    }}')
    L.append(f'{ind}}}')
    return L


def elem_decl(elem):
    b, dims = base_of(elem)
    if dims:
        return f'{b}[{"][".join(dims)}]'.replace('[', '_ARR_', 0) if False else b + ''.join(f'[{x}]' for x in dims)
    return b


def elem_typename(elem):
    return elem_decl(elem)


def dims_loop(dims, body_fn, ind):
    """nest loops over array dims, body_fn(index_suffix, ind)"""
    L = []
    idx = ''
    for i, dmn in enumerate(dims):
        v = f'i{i}'
        L.append(f'{ind}for (uint32_t {v} = 0; {v} < (uint32_t)({dmn}); ++{v}) {{')
        ind += '    '
        idx += f'[{v}]'
    L.extend(body_fn(idx, ind))
    for _ in dims:
        ind = ind[:-4]
        L.append(f'{ind}}}')
    return L


for sn in needed:
    st = structs[sn]
    emit(f'static void Load_{sn}(Zone &z, {sn} *base, uint32_t n)')
    emit('{')
    emit(f'    {sn} *const saved = cur_{sn};')
    emit(f'    for (uint32_t e = 0; e < n && !z.failed(); ++e) {{')
    emit(f'        {sn} *p = &base[e];')
    emit(f'        cur_{sn} = p;')
    emit(f'        (void)p;')
    members = st['members']
    if sn in orders:
        first = [m for o in orders[sn] for m in members if m[1] == o]
        members = first + [m for m in members if m[1] not in orders[sn]]
    for mt, mn, dims in members:
        b, _ = base_of(mt)
        inner = ptr_inner(b)
        key = f'{sn}.{mn}'
        if inner is not None:
            body = lambda idx, ind, mn=mn, inner=inner, key=key: ptr_code(sn, mn, f'&p->{mn}{idx}', inner, key, ind)
            for l in dims_loop(dims, body, '        '):
                emit(l)
        elif b in structs and structs[b]['kind'] == 'union':
            arms = [(at, an, ad) for at, an, ad in structs[b]['members'] if f'{key}.{an}' in spec]
            if not arms:
                continue
            for at, an, ad in arms:
                akey = f'{key}.{an}'
                used_spec.add(akey)
                cond = spec[akey].get('when', 'true')
                ainner = ptr_inner(at)

                def body(idx, ind, at=at, an=an, ad=ad, akey=akey, cond=cond, ainner=ainner):
                    L = [f'{ind}if ({cond}) {{']
                    if ainner is not None:
                        # an array arm (e.g. a node's child[2]): one loop per dimension, j0, j1, ...
                        aidx, aind = '', ind + '    '
                        for k, dmn in enumerate(ad):
                            L.append(f'{aind}for (uint32_t j{k} = 0; j{k} < (uint32_t)({dmn}); ++j{k}) {{')
                            aidx += f'[j{k}]'
                            aind += '    '
                        L += ptr_code(sn, f'{mn}_{an}', f'&p->{mn}{idx}.{an}{aidx}', ainner, akey, aind)
                        for _ in ad:
                            aind = aind[:-4]
                            L.append(f'{aind}}}')
                    elif spec[akey].get('kind') == 'custom':
                        L.append(f'{ind}    Custom_{sn}_{mn}_{an}(z, p, &p->{mn}{idx}.{an});')
                    elif at in structs and has_ptr_cache.get(at):
                        L.append(f'{ind}    Load_{at}(z, &p->{mn}{idx}.{an}, 1);')
                    L.append(f'{ind}}}')
                    return L
                for l in dims_loop(dims, body, '        '):
                    emit(l)
        elif b in structs and has_ptr_cache.get(b):
            if dims:
                total = '*'.join(f'({x})' for x in dims)
                emit(f'        Load_{b}(z, ({b} *)&p->{mn}, (uint32_t)({total}));')
            else:
                emit(f'        Load_{b}(z, &p->{mn}, 1);')
    emit('    }')
    emit(f'    cur_{sn} = saved;')
    emit('}')

# asset dispatch
emit('static void Load_XAssetHeader(Zone &z, int type, XAssetHeader *header)')
emit('{')
emit('    T4Ptr<void> *slot = &header->data;')
emit('    (void)slot;')
emit('    switch (type)')
emit('    {')
for enum, st, expr in assets:
    emit(f'    case {enum}: {{')
    emit(f'        T4Ptr<{st}> *s = (T4Ptr<{st}> *)slot;')
    emit(f'        {st} *p = nullptr; (void)p;')
    for l in ptr_code('XAssetHeader', st, 's', st, f'XAssetHeader.{st}', '        '):
        emit(l)
    emit('        break;')
    emit('    }')
emit('    default:')
emit('        z.Fail("asset type %d (%s) has no loader", type, AssetTypeName(type));')
emit('        break;')
emit('    }')
emit('}')
emit('static const char *AssetName(Zone &z, int type, uint32_t handle)')
emit('{')
emit('    switch (type)')
emit('    {')
for enum, st, expr in assets:
    emit(f'    case {enum}: {{')
    emit(f'        const {st} *p = (const {st} *)z.ResolveRaw(handle);')
    emit(f'        return p ? ({expr}) : "";')
    emit('    }')
emit('    default:')
emit('        return "";')
emit('    }')
emit('}')
emit('// clang-format on')

missing = [k for k in spec if k not in used_spec and not k.startswith('XAssetHeader')]
for k in missing:
    print(f'warning: spec entry {k} matched nothing', file=sys.stderr)
cust = sorted(set(customs))
if cust:
    print('custom loaders needed (t4_custom.inc):', ', '.join(f for f, _ in cust), file=sys.stderr)
open(OUT, 'w').write('\n'.join(out) + '\n')
print(f'{OUT}: {len(needed)} struct loaders, {len(assets)} asset types')
