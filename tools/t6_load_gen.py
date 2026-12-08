#!/usr/bin/env python3
"""Generate src/database/t6/t6_load_gen.inc: the Black Ops II zone stream loaders.

Inputs: src/database/t6/t6_xasset.h (tools/t6_structs_gen.py) and src/database/t6/t6_zone.cmd, OpenAssetTools'
ZoneCode command files for T6 (T6_Commands.txt + XAssets/*.txt, GPL-3.0) concatenated, kept in the tree so fixes
found against real zones can be made there. The loaders follow OpenAssetTools' ZoneLoadTemplate semantics on the
32-bit layout (pointers stay 4-byte handles; t6::Zone resolves them):
  - an asset streams depth first: its struct in TEMP, then (in VIRTUAL) each pointer member in declaration order
    (`reorder` first) followed by what it points at, recursively; embedded structs and arrays are walked in place
  - a pointer slot 0xFFFFFFFF = data follows; 0xFFFFFFFE = follows, and reserve an alias slot (only for data in TEMP:
    asset structs and members with `set block ... XFILE_BLOCK_TEMP`); any other value of a `reusable` member is an
    earlier allocation ((block << 29 | offset) + 1), of a TEMP member the alias slot that holds it
  - `set condition m <expr>|never`, unions: the first arm whose condition holds (an arm without one is the else)
  - `set arraysize m <expr>`: a variable-length array at the end of a struct; the struct's allocation is
    offsetof(m) + entries * sizeof(element), worked out from the stream before it is read
Expressions: a bare name or a path a::b is a member of the `use` struct (the rule's root); Type::m names the
innermost enclosing Type being loaded (cur_Type).
"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
HDR = os.path.join(ROOT, 'src/database/t6/t6_xasset.h')
CMD = os.path.join(ROOT, 'src/database/t6/t6_zone.cmd')
OUT = os.path.join(ROOT, 'src/database/t6/t6_load_gen.inc')

# ---------------------------------------------------------------- header
text = open(HDR).read()
structs = {}      # name -> {'kind', 'members': [(type, name, dims)], 'minalign'}
typedefs = {}     # alias -> base type
allocalign_t = {}  # typedef alias -> allocation alignment
enum_names = set(re.findall(r'^\s{4}enum\s+(\w+)', text, re.M))
cur = None
depth_skip = 0
lines = text.split('\n')
i = 0
while i < len(lines):
    line = lines[i]
    i += 1
    code = line.split('//')[0].rstrip()
    m = re.match(r'^    typedef\s+(.+?)\s+(\w+)\s*((?:\[\w+\])*)\s*;', line)
    if m and cur is None:
        typedefs[m.group(2)] = m.group(1).strip() + m.group(3)
        a = re.search(r'allocalign (\d+)', line)
        if a:
            allocalign_t[m.group(2)] = int(a.group(1))
        continue
    m = re.match(r'^    (struct|union)\s+(?:alignas\((\d+)\)\s+)?(\w+)\s*(?:/\*\s*align32\s+(\d+)\s*\*/)?\s*$', code)
    if m and cur is None:
        cur = {'kind': m.group(1), 'members': [], 'minalign': int(m.group(4) or m.group(2) or 0)}
        structs[m.group(3)] = cur
        continue
    if cur is None:
        continue
    if code.startswith('    };'):
        cur = None
        continue
    s = code.strip()
    if re.match(r'^(struct|union)\s*$', s):  # anonymous nested block: no pointers in T6 (checked)
        d = 0
        while i < len(lines):
            t = lines[i].strip()
            i += 1
            if t.startswith('{'):
                d += 1
            elif t.startswith('}'):
                d -= 1
                if d == 0:
                    break
            elif 'T6Ptr' in t:
                cur['anon_ptrs'] = True  # never streamed (dvar limits); a loader reaching it would fail below
        continue
    if not s.endswith(';') or s.startswith(('static_assert', '{', '}')):
        continue
    s = s[:-1].strip()
    if re.search(r':\s*\d+$', s):  # bitfield
        typ, name = s.split(':')[0].rsplit(None, 1)
        cur['members'].append((typ.strip(), name, []))
        continue
    m = re.match(r'^(.*?)([A-Za-z_]\w*)\s*((?:\[[^\]]+\])*)$', s)
    typ, name = m.group(1).strip(), m.group(2)
    dims = [d.strip() for d in re.findall(r'\[([^\]]+)\]', m.group(3))]
    typ = re.sub(r'\bconst\s+', '', typ).strip()
    cur['members'].append((typ, name, dims))


def ptr_inner(t):
    m = re.match(r'^T6Ptr<(.*)>$', t.strip())
    return m.group(1).strip() if m else None


def split_arr(t):
    """'float[3]' -> ('float', ['3'])"""
    m = re.match(r'^(.*?)((?:\[\w+\])*)$', t.strip())
    return m.group(1).strip().replace('const ', ''), re.findall(r'\[(\w+)\]', m.group(2))


def resolve(t):
    """follow typedefs to a struct/union name if there is one"""
    seen = 0
    while t in typedefs and seen < 8:
        t = typedefs[t]
        seen += 1
    return t


def struct_of(t):
    b, dims = split_arr(t)
    r = resolve(b)
    rb, rdims = split_arr(r)
    return (rb if rb in structs else None), dims + rdims


# ---------------------------------------------------------------- commands
src = open(CMD).read()
src = re.sub(r'//[^\n]*', '', src)
asset_types = {}   # struct -> [enum, ...]
ASSET_ENUM = {}    # OAT alias -> ASSET_TYPE_*
t6h_aliases = {
    'AssetPhysPreset': 'ASSET_TYPE_PHYSPRESET', 'AssetPhysConstraints': 'ASSET_TYPE_PHYSCONSTRAINTS',
    'AssetDestructibleDef': 'ASSET_TYPE_DESTRUCTIBLEDEF', 'AssetXAnim': 'ASSET_TYPE_XANIMPARTS',
    'AssetXModel': 'ASSET_TYPE_XMODEL', 'AssetMaterial': 'ASSET_TYPE_MATERIAL',
    'AssetTechniqueSet': 'ASSET_TYPE_TECHNIQUE_SET', 'AssetImage': 'ASSET_TYPE_IMAGE',
    'AssetSoundBank': 'ASSET_TYPE_SOUND', 'AssetSoundPatch': 'ASSET_TYPE_SOUND_PATCH',
    'AssetClipMapPvs': 'ASSET_TYPE_CLIPMAP_PVS', 'AssetComWorld': 'ASSET_TYPE_COMWORLD',
    'AssetGameWorldSp': 'ASSET_TYPE_GAMEWORLD_SP', 'AssetGameWorldMp': 'ASSET_TYPE_GAMEWORLD_MP',
    'AssetMapEnts': 'ASSET_TYPE_MAP_ENTS', 'AssetGfxWorld': 'ASSET_TYPE_GFXWORLD', 'AssetLightDef': 'ASSET_TYPE_LIGHT_DEF',
    'AssetFont': 'ASSET_TYPE_FONT', 'AssetFontIcon': 'ASSET_TYPE_FONTICON', 'AssetMenuList': 'ASSET_TYPE_MENULIST',
    'AssetMenu': 'ASSET_TYPE_MENU', 'AssetLocalize': 'ASSET_TYPE_LOCALIZE_ENTRY', 'AssetWeapon': 'ASSET_TYPE_WEAPON',
    'AssetAttachment': 'ASSET_TYPE_ATTACHMENT', 'AssetAttachmentUnique': 'ASSET_TYPE_ATTACHMENT_UNIQUE',
    'AssetWeaponCamo': 'ASSET_TYPE_WEAPON_CAMO', 'AssetSoundDriverGlobals': 'ASSET_TYPE_SNDDRIVER_GLOBALS',
    'AssetFx': 'ASSET_TYPE_FX', 'AssetImpactFx': 'ASSET_TYPE_IMPACT_FX', 'AssetRawFile': 'ASSET_TYPE_RAWFILE',
    'AssetStringTable': 'ASSET_TYPE_STRINGTABLE', 'AssetLeaderboard': 'ASSET_TYPE_LEADERBOARD',
    'AssetXGlobals': 'ASSET_TYPE_XGLOBALS', 'AssetDDL': 'ASSET_TYPE_DDL', 'AssetGlasses': 'ASSET_TYPE_GLASSES',
    'AssetEmblemSet': 'ASSET_TYPE_EMBLEMSET', 'AssetScript': 'ASSET_TYPE_SCRIPTPARSETREE',
    'AssetKeyValuePairs': 'ASSET_TYPE_KEYVALUEPAIRS', 'AssetVehicle': 'ASSET_TYPE_VEHICLEDEF',
    'AssetMemoryBlock': 'ASSET_TYPE_MEMORYBLOCK', 'AssetAddonMapEnts': 'ASSET_TYPE_ADDON_MAP_ENTS',
    'AssetTracer': 'ASSET_TYPE_TRACER', 'AssetSkinnedVerts': 'ASSET_TYPE_SKINNEDVERTS', 'AssetQdb': 'ASSET_TYPE_QDB',
    'AssetSlug': 'ASSET_TYPE_SLUG', 'AssetFootstepTable': 'ASSET_TYPE_FOOTSTEP_TABLE',
    'AssetFootstepFxTable': 'ASSET_TYPE_FOOTSTEPFX_TABLE', 'AssetZBarrier': 'ASSET_TYPE_ZBARRIER',
}

rules = {}        # (root, parts) -> dict
struct_block = {}  # asset struct -> block
type_align = {}   # struct -> alloc alignment expr
orders = {}       # struct -> [member order]
use = None


def is_member(sname, mname):
    st = structs.get(sname)
    return st is not None and any(n == mname for _, n, _ in st['members'])


def path_key(path):
    parts = path.split('::')
    if parts[0] in structs and not is_member(use, parts[0]):
        return parts[0], tuple(parts[1:])
    return use, tuple(parts)


def rule(path):
    k = path_key(path)
    return k, rules.setdefault(k, {})


for stmt in src.split(';'):
    s = ' '.join(stmt.split())
    if not s:
        continue
    if s.startswith('#include') or s.startswith(('game ', 'wordsize ', 'block ')):
        continue
    if s.startswith('asset '):
        _, st, alias = s.split()
        asset_types.setdefault(st, []).append(t6h_aliases[alias])
        continue
    if s.startswith('use '):
        use = s.split()[1]
        if use not in structs:
            sys.exit(f'use of unknown struct {use}')
        continue
    m = re.match(r'^reorder(?:\s+(\w+))?\s*:\s*(.*)$', s)
    if m:
        # OpenAssetTools SequenceReorder: the listed members first, then the rest; with "... a b c" the members up
        # to and including a keep their place, then b c, then the rest. Successive reorders apply in turn.
        st = m.group(1) or use
        names = m.group(2).split()
        cur_order = orders.get(st) or [mn for _, mn, _ in structs[st]['members']]
        find_first = names and names[0] == '...'
        if find_first:
            names = names[1:]
        anchor = names[0] if find_first else None
        listed = names[1:] if find_first else names
        for nme in names:
            if nme not in cur_order:
                sys.exit(f'reorder {st}: no member {nme}')
        old = [x for x in cur_order if x not in listed]
        new = []
        if find_first:
            while old:
                x = old.pop(0)
                new.append(x)
                if x == anchor:
                    break
        orders[st] = new + listed + old
        continue
    m = re.match(r'^set (\w+)\s+(.*)$', s)
    if not m:
        sys.exit(f'unknown command: {s}')
    cmd, rest = m.group(1), m.group(2)
    if cmd == 'action':
        continue
    if cmd == 'block':
        args = rest.split()
        if len(args) == 1:
            struct_block[use] = args[0]
        else:
            k, r = rule(args[0])
            r['block'] = args[1]
        continue
    if cmd in ('string', 'scriptstring', 'reusable'):
        k, r = rule(rest)
        r[cmd] = True
        continue
    if cmd == 'assetref':
        p, _ = rest.split()
        k, r = rule(p)
        r['string'] = True
        continue
    if cmd in ('count', 'condition', 'arraysize', 'arraycount', 'allocalign'):
        p, expr = rest.split(None, 1)
        if cmd == 'allocalign' and p in structs and not is_member(use, p):
            type_align[p] = expr
            continue
        k, r = rule(p)
        if cmd == 'condition':
            if expr == 'never':
                r['never'] = True
            elif expr != 'always':
                r['when'] = expr
        else:
            r[cmd] = expr
        r.setdefault('_expr_root', k[0])
        continue
    sys.exit(f'unhandled command: {s}')

ASSET_STRUCTS = set(asset_types)
used_rules = set()

# ---------------------------------------------------------------- expressions
TOKEN = re.compile(r'0x[0-9a-fA-F]+[uU]?|[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*|\d+\.?\d*[uUlLfF]*'
                   r'|==|!=|<=|>=|&&|\|\||<<|>>|\S')


def member_type(sname, mname):
    for mt, mn, dims in structs.get(sname, {'members': []})['members']:
        if mn == mname:
            return mt, dims
    return None, None


def path_expr(base, sname, parts):
    """C++ for member path parts of the struct sname at pointer expression base; a pointer member on the way is
    resolved through the zone (it was streamed before the member that needs it)"""
    e, t = base, sname
    for k, part in enumerate(parts):
        e = f'{e}->{part}' if k == 0 or e.endswith(')') and False else e + ('.' if k else '->') + part
        if k == 0:
            e = f'{base}->{part}'
        mt, dims = member_type(t, part)
        if mt is None:
            return e
        inner = ptr_inner(split_arr(mt)[0])
        if inner is not None and k + 1 < len(parts) and not dims:
            e = f'z.Resolve({e})'
            t = struct_of(inner)[0]
            # the next part is reached with ->
            rest = parts[k + 1:]
            return path_expr(e, t, rest) if t else e + '->' + '.'.join(rest)
        t = struct_of(mt)[0] or t
    return e


def tr(expr, root, pvar='p'):
    out = []
    for tok in TOKEN.findall(expr):
        if re.match(r'[A-Za-z_]', tok):
            parts = tok.split('::')
            if parts[0] == root and len(parts) > 1:
                out.append(path_expr(pvar, root, parts[1:]))
            elif is_member(root, parts[0]):
                out.append(path_expr(pvar, root, parts))
            elif parts[0] in structs and len(parts) > 1:
                out.append(path_expr(f'cur_{parts[0]}', parts[0], parts[1:]))
            else:
                out.append(tok)  # enum constant, sizeof
        else:
            out.append(tok)
    return ' '.join(out).replace(' [ ', '[').replace(' ]', ']')


def get_rule(root, parts):
    k = (root, tuple(parts))
    if k in rules:
        used_rules.add(k)
        return rules[k]
    return {}


def has_deeper(root, parts):
    n = len(parts)
    return any(k[0] == root and len(k[1]) > n and k[1][:n] == tuple(parts) for k in rules)


# ---------------------------------------------------------------- pointer analysis
has_ptr_cache = {}


def type_has_ptrs(t):
    if ptr_inner(split_arr(t)[0]) is not None:
        return True
    sn, _ = struct_of(t)
    if sn is None:
        return False
    if sn in has_ptr_cache:
        return has_ptr_cache[sn]
    has_ptr_cache[sn] = False
    r = any(type_has_ptrs(mt) for mt, _, _ in structs[sn]['members'])
    has_ptr_cache[sn] = r
    return r


for sn in structs:
    type_has_ptrs(sn)


def member_needs(root, parts, mt):
    """does this member need code: pointers, or rules below it from this root"""
    return type_has_ptrs(mt) or has_deeper(root, parts) or (tuple(parts) and (root, tuple(parts)) in rules and
                                                            'arraysize' in rules[(root, tuple(parts))])


# ---------------------------------------------------------------- dynamic sizes
def dyn_member(root, sname, parts):
    """the member of struct sname (at path parts from root) that ends in a variable-length array, or None"""
    for mt, mn, dims in structs[sname]['members']:
        p = parts + (mn,)
        r = rules.get((root, p), {})
        if 'arraysize' in r or has_deeper(root, p) and any('arraysize' in rules[k] for k in rules
                                                          if k[0] == root and k[1][:len(p)] == p):
            return mt, mn, dims
    return None


dyn_roots = sorted({k[0] for k, r in rules.items() if 'arraysize' in r})


def dyn_size_code(root, sname, lv, parts, ind):
    """lines computing `sz` = bytes of the object of type sname at lvalue lv (relative to p), dynamic"""
    st = structs[sname]
    L = []
    if st['kind'] == 'struct':
        dm = dyn_member(root, sname, parts)
        if dm is None:
            L.append(f'{ind}sz = (uint32_t)sizeof({sname});')
            return L
        mt, mn, dims = dm
        p = parts + (mn,)
        r = get_rule(root, p)
        off = f'(uint32_t)((const uint8_t *)&{lv}.{mn} - (const uint8_t *)&{lv})'
        if 'arraysize' in r:
            eb, edims = split_arr(mt)
            L.append(f'{ind}sz = {off} + (uint32_t)({tr(r["arraysize"], root)}) * (uint32_t)sizeof({mt});')
        else:
            sub, _ = struct_of(mt)
            L += dyn_size_code(root, sub, f'{lv}.{mn}', p, ind)
            L.append(f'{ind}sz += {off};')
        return L
    # union: the arm the conditions pick
    arms = []
    for mt, mn, dims in st['members']:
        r = get_rule(root, parts + (mn,))
        if r.get('never'):
            continue
        arms.append((mt, mn, dims, r))
    arms = [a for a in arms if 'when' in a[3]] + [a for a in arms if 'when' not in a[3]]
    first = True
    for idx, (mt, mn, dims, r) in enumerate(arms):
        p = parts + (mn,)
        cond = r.get('when')
        last = idx == len(arms) - 1
        if first:
            head = f'{ind}if ({tr(cond, root)}) {{' if cond else f'{ind}{{'
        elif cond:
            head = f'{ind}else if ({tr(cond, root)}) {{'
        else:
            head = f'{ind}else {{'
        L.append(head)
        if 'arraysize' in r:
            L.append(f'{ind}    sz = (uint32_t)({tr(r["arraysize"], root)}) * (uint32_t)sizeof({mt});')
        else:
            sub, _ = struct_of(mt)
            if sub and has_deeper(root, p):
                L += dyn_size_code(root, sub, f'{lv}.{mn}', p, ind + '    ')
            else:
                L.append(f'{ind}    sz = (uint32_t)sizeof({mt}{"".join(f"[{d}]" for d in dims)});')
        L.append(f'{ind}}}')
        first = False
        if not cond:
            break
    return L


# ---------------------------------------------------------------- code
out = []
emit = out.append
needed = [sn for sn in structs if has_ptr_cache.get(sn)]

emit('// GENERATED by tools/t6_load_gen.py from t6_xasset.h and t6_zone.cmd. Do not edit by hand.')
emit('// clang-format off')
for sn in needed:
    emit(f'[[maybe_unused]] static void Load_{sn}(Zone &z, {sn} *p, uint32_t n);')
for sn in structs:
    emit(f'[[maybe_unused]] static thread_local {sn} *cur_{sn};')
for root in dyn_roots:
    emit(f'static uint32_t DynSize_{root}(const {root} *p)')
    emit('{')
    emit('    uint32_t sz = 0;')
    for l in dyn_size_code(root, root, '(*p)', (), '    '):
        emit(l)
    emit('    return sz;')
    emit('}')


def alloc_align(root, parts, elem):
    r = rules.get((root, tuple(parts)), {})
    if 'allocalign' in r:
        return f'(uint32_t)({tr(r["allocalign"], root)})'
    b, dims = split_arr(elem)
    if b in allocalign_t:
        return str(allocalign_t[b])
    sn, _ = struct_of(b)
    if sn and sn in type_align:
        return type_align[sn]
    a = f'(uint32_t)alignof({b})'
    if sn and structs[sn]['minalign']:
        a = f'std::max<uint32_t>({a}, {structs[sn]["minalign"]})'
    return a


BLOCKS = {'XFILE_BLOCK_TEMP': 'BLOCK_TEMP', 'XFILE_BLOCK_RUNTIME_VIRTUAL': 'BLOCK_RUNTIME_VIRTUAL',
          'XFILE_BLOCK_RUNTIME_PHYSICAL': 'BLOCK_RUNTIME_PHYSICAL', 'XFILE_BLOCK_DELAY_VIRTUAL': 'BLOCK_DELAY_VIRTUAL',
          'XFILE_BLOCK_DELAY_PHYSICAL': 'BLOCK_DELAY_PHYSICAL', 'XFILE_BLOCK_VIRTUAL': 'BLOCK_VIRTUAL',
          'XFILE_BLOCK_PHYSICAL': 'BLOCK_PHYSICAL', 'XFILE_BLOCK_STREAMER_RESERVE': 'BLOCK_STREAMER_RESERVE'}


def ptr_code(root, parts, slot, elem, ind, depth=0, elem_of_array=False, rule_override=None):
    """code for one pointer slot: `slot` is a T6Ptr<elem>*; the rule is at (root, parts)"""
    r = {} if elem_of_array else (rule_override if rule_override is not None else get_rule(root, parts))
    keyname = f'{root}.{"::".join(parts)}' + ('[]' if elem_of_array else '')
    b, dims = split_arr(elem)
    sn, _ = struct_of(elem)
    is_asset = b in ASSET_STRUCTS and not dims
    is_string = (r.get('string') and b == 'char') or (b == 'char' and not dims and 'count' not in r)
    if r.get('never'):
        return [f'{ind}// {keyname}: never streamed']
    if is_string:
        return [f'{ind}z.LoadXString({slot});']
    inner = ptr_inner(b)
    if b == 'void' and 'count' not in r:
        return [f'{ind}if (({slot})->v) z.Fail("unspecified void pointer {keyname} = 0x%08x", ({slot})->v);']
    if b == 'void':
        b, elem = 'uint8_t', 'uint8_t'
    block = BLOCKS[r['block']] if 'block' in r else None
    in_temp = is_asset or block == 'BLOCK_TEMP'
    reusable = r.get('reusable') or in_temp or elem_of_array
    count = '1' if is_asset else (tr(r['count'], root) if 'count' in r else '1')
    dv, et = f'd{depth}', f'E{depth}'
    align = alloc_align(root, parts, elem) if not is_asset else alloc_align(b, (), b)
    dyn = sn in dyn_roots and not dims
    L = [f'{ind}if (({slot})->v) {{',
         f'{ind}    using {et} = {b}{"".join(f"[{d}]" for d in dims)};',
         f'{ind}    if (({slot})->v == 0xFFFFFFFFu || ({slot})->v == 0xFFFFFFFEu) {{']
    if is_asset:
        L.append(f'{ind}        z.Push(BLOCK_TEMP);')
    elif block:
        L.append(f'{ind}        z.Push({block});')
    L.append(f'{ind}        uint32_t *ins = ({slot})->v == 0xFFFFFFFEu ? z.InsertPointer() : nullptr;')
    L.append(f'{ind}        const uint32_t cnt = (uint32_t)({count});')
    L.append(f'{ind}        uint32_t h = 0;')
    L.append(f'{ind}        T6_TRACE(z, "{keyname}", cnt);')
    if dyn:
        L.append(f'{ind}        if (cnt != 1) z.Fail("{keyname}: %u variable-length elements", cnt);')
        L.append(f'{ind}        const uint32_t bytes = DynSize_{sn}((const {sn} *)z.Peek(sizeof({et})));')
    else:
        L.append(f'{ind}        const uint32_t bytes = (uint32_t)sizeof({et}) * cnt;')
    L.append(f'{ind}        {et} *{dv} = ({et} *)z.AllocRead(bytes, {align}, &h);')
    L.append(f'{ind}        ({slot})->v = h;')
    if is_asset:
        L.append(f'{ind}        z.Push(BLOCK_VIRTUAL);')
    if sn and has_ptr_cache.get(sn) and not dims:
        L.append(f'{ind}        if ({dv}) Load_{sn}(z, ({sn} *){dv}, cnt);')
    elif sn and has_ptr_cache.get(sn) and dims:
        tot = '*'.join(f'({d})' for d in dims)
        L.append(f'{ind}        if ({dv}) Load_{sn}(z, ({sn} *){dv}, cnt * {tot});')
    elif inner is not None and not dims:
        kv = f'k{depth}'
        L.append(f'{ind}        for (uint32_t {kv} = 0; {dv} && {kv} < cnt && !z.failed(); ++{kv}) {{')
        L += ptr_code(root, parts, f'&{dv}[{kv}]', inner, ind + '            ', depth + 1, True)
        L.append(f'{ind}        }}')
    if is_asset:
        L.append(f'{ind}        z.Pop();')
    L.append(f'{ind}        if (ins) *ins = h;')
    if is_asset or block:
        L.append(f'{ind}        z.Pop();')
    L.append(f'{ind}    }} else {{')
    if in_temp:
        L.append(f'{ind}        z.ConvertOffsetToAlias(&({slot})->v);')
    elif reusable:
        L.append(f'{ind}        z.ConvertOffsetToPointer(&({slot})->v);')
    else:
        L.append(f'{ind}        z.StalePointer(&({slot})->v, "{keyname}");')
    L.append(f'{ind}    }}')
    if in_temp:
        L.append(f'{ind}    z.RegisterAliasSlot({slot});')
    L.append(f'{ind}}}')
    return L


def dims_loop(dims, body_fn, ind):
    L, idx = [], ''
    for k, d in enumerate(dims):
        v = f'i{len(ind)}_{k}'
        L.append(f'{ind}for (uint32_t {v} = 0; {v} < (uint32_t)({d}); ++{v}) {{')
        ind += '    '
        idx += f'[{v}]'
    L += body_fn(idx, ind)
    for _ in dims:
        ind = ind[:-4]
        L.append(f'{ind}}}')
    return L


def member_code(root, parts, lv, mt, mn, dims, ind):
    """code for one member `mn` (type mt, dims) of the object at lvalue lv"""
    p = tuple(parts) + (mn,)
    r = get_rule(root, p)
    if r.get('never'):
        return []
    L = []
    inner = ptr_inner(split_arr(mt)[0])
    sn, tdims = struct_of(mt)
    # array element count: arraysize/arraycount override the declared size of the first dimension
    adims = list(dims)
    if adims and ('arraysize' in r or 'arraycount' in r):
        adims[0] = tr(r.get('arraysize', r.get('arraycount')), root)
    if inner is not None:
        idx_keys = [k for k in rules if k[0] == root and len(k[1]) == len(p) and k[1][:-1] == p[:-1]
                    and k[1][-1].startswith(mn + '[')]
        if idx_keys:
            import itertools
            for combo in itertools.product(*[range(int(d)) for d in adims]):
                idx = ''.join(f'[{c}]' for c in combo)
                k = (root, p[:-1] + (mn + idx,))
                merged = dict(r)
                if k in rules:
                    used_rules.add(k)
                    merged.update(rules[k])
                L += ptr_code(root, p, f'&{lv}.{mn}{idx}', inner, ind, rule_override=merged)
            return L
        return dims_loop(adims, lambda idx, ind2: ptr_code(root, p, f'&{lv}.{mn}{idx}', inner, ind2), ind)
    if sn is None:
        return []
    if has_deeper(root, p):
        def body(idx, ind2):
            return gen_object(root, sn, f'{lv}.{mn}{idx}', p, ind2)
        return dims_loop(adims, body, ind)
    if has_ptr_cache.get(sn):
        if adims:
            tot = '*'.join(f'({d})' for d in adims)
            return [f'{ind}Load_{sn}(z, ({sn} *)&{lv}.{mn}, (uint32_t)({tot}));']
        return [f'{ind}Load_{sn}(z, &{lv}.{mn}, 1);']
    return []


def gen_object(root, sname, lv, parts, ind):
    """code for the members of the object of type sname at lvalue lv, rules from root at path parts"""
    st = structs[sname]
    L = []
    inline = tuple(parts) != ()
    if inline:
        L.append(f'{ind}{{ {sname} *const saved_{sname} = cur_{sname}; cur_{sname} = &{lv};')
    members = st['members']
    if sname in orders:
        byname = {m[1]: m for m in members}
        members = [byname[o] for o in orders[sname]]
    if st['kind'] == 'struct':
        for mt, mn, dims in members:
            L += member_code(root, parts, lv, mt, mn, dims, ind)
    else:
        arms = []
        for mt, mn, dims in members:
            r = get_rule(root, tuple(parts) + (mn,))
            if r.get('never'):
                continue
            if not member_needs(root, tuple(parts) + (mn,), mt) and 'when' not in r:
                continue
            arms.append((mt, mn, dims, r))
        # OpenAssetTools UnionsPostProcessor: the one arm without a condition goes last (the else)
        arms = [a for a in arms if 'when' in a[3]] + [a for a in arms if 'when' not in a[3]]
        for k, (mt, mn, dims, r) in enumerate(arms):
            cond = r.get('when')
            body = member_code(root, parts, lv, mt, mn, dims, ind + '    ')
            if k == 0:
                L.append(f'{ind}if ({tr(cond, root)}) {{' if cond else f'{ind}{{')
            elif cond:
                L.append(f'{ind}else if ({tr(cond, root)}) {{')
            else:
                L.append(f'{ind}else {{')
            L += body
            L.append(f'{ind}}}')
            if not cond:
                break
    if inline:
        L.append(f'{ind}cur_{sname} = saved_{sname}; }}')
    return L


for sn in structs:
    if structs[sn].get('anon_ptrs') and sn in needed:
        sys.exit(f'{sn} has pointers in an anonymous block and is streamed')
for sn in needed:
    emit(f'static void Load_{sn}(Zone &z, {sn} *base, uint32_t n)')
    emit('{')
    emit(f'    {sn} *const saved = cur_{sn};')
    emit(f'    for (uint32_t e = 0; e < n && !z.failed(); ++e) {{')
    emit(f'        {sn} *p = &base[e];')
    emit(f'        cur_{sn} = p;')
    for l in gen_object(sn, sn, '(*p)', (), '        '):
        emit(l)
    emit('    }')
    emit(f'    cur_{sn} = saved;')
    emit('}')

# asset dispatch
NAME_EXPR = {'Material': 'p->info.name', 'menuDef_t': 'p->window.name', 'Font_s': 'p->fontName',
             'WeaponVariantDef': 'p->szInternalName', 'WeaponAttachment': 'p->szInternalName',
             'WeaponAttachmentUnique': 'p->szInternalName', 'LocalizeEntry': 'p->name'}
emit('static void Load_XAssetHeader(Zone &z, int type, T6Ptr<void> *slot)')
emit('{')
emit('    switch (type)')
emit('    {')
for st, enums_ in asset_types.items():
    for en in enums_ + (['ASSET_TYPE_CLIPMAP'] if st == 'clipMap_t' else []):
        emit(f'    case {en}:')
    emit('    {')
    emit(f'        T6Ptr<{st}> *s = (T6Ptr<{st}> *)slot;')
    for l in ptr_code('XAssetHeader', (st,), 's', st, '        '):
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
for st, enums_ in asset_types.items():
    for en in enums_ + (['ASSET_TYPE_CLIPMAP'] if st == 'clipMap_t' else []):
        emit(f'    case {en}:')
    expr = NAME_EXPR.get(st)
    if expr is None:
        expr = 'p->name' if is_member(st, 'name') else None
    emit('    {')
    if expr:
        emit(f'        const {st} *p = (const {st} *)z.ResolveRaw(handle);')
        emit(f'        return p ? z.String({expr}) : "";')
    else:
        emit('        (void)z; (void)handle;')
        emit(f'        return "({st})";')
    emit('    }')
emit('    default:')
emit('        return "";')
emit('    }')
emit('}')
emit('// clang-format on')

for k in rules:
    if k not in used_rules and k[0] in structs:
        print(f'warning: rule {k[0]}.{"::".join(k[1])} matched nothing', file=sys.stderr)
open(OUT, 'w').write('\n'.join(out) + '\n')
print(f'{OUT}: {len(needed)} struct loaders, {len(dyn_roots)} variable-length structs, '
      f'{sum(len(v) for v in asset_types.values())} asset types')
