# GPL-2.0-only. Diff the first console graph of two headless unlock logs (HLSnnnnnn.TXT), handles named by
# device path or image file path instead of address. Usage: python -I graphdiff.py A.TXT B.TXT
import sys, re
from collections import defaultdict

DP = '09576e91-6d3f-11d2-8e39-00a0c969723b'
LOADED = '5b1b31a1-9562-11d2-8e3f-00a0c969723b'
NAMES = {DP: 'DevicePath', LOADED: 'LoadedImage', '9042a9de-23dc-4a38-96fb-7aded080516a': 'GOP',
         '387477c2-69c7-11d2-8e39-00a0c969723b': 'TextOut', '4cf5b200-68b8-4ca5-9eec-b23e3f50029a': 'PciIo',
         '1c0c34f6-d380-41fa-a049-8ad06c1a66aa': 'EdidDiscovered', 'bd8c1056-9f36-44ec-92a8-a6337f817986': 'EdidActive',
         '18a031ab-b443-4d1a-a5c0-0c09261e9f71': 'DriverBinding', '387477c1-69c7-11d2-8e39-00a0c969723b': 'TextIn',
         'bb25cf6f-f1d4-11d2-9a0c-0090273fc1fd': 'SerialIo?', '5b1b31a1-9562-11d2-8e3f-00a0c969723b': 'LoadedImage'}


def parse(path):
    lines = open(path, errors='replace').read().splitlines()
    end = next(i for i, l in enumerate(lines) if l.startswith(('console-prepare-preflight', 'pci-decode-restore-result')))
    lines = lines[:end]
    handles, cur, proto = {}, None, None
    for l in lines:
        m = re.match(r'handle id=0x([0-9a-f]+)', l)
        if m:
            cur = handles.setdefault(m.group(1), {'protos': defaultdict(list), 'path': [], 'file': []}); proto = None; continue
        if cur is None: continue
        m = re.match(r'protocol guid=(\S+)', l)
        if m: proto = m.group(1); cur['protos'][proto]; continue
        m = re.match(r'open agent=0x([0-9a-f]+) controller=0x([0-9a-f]+) attributes=0x([0-9a-f]+)', l)
        if m and proto: cur['protos'][proto].append((m.group(1), m.group(2), int(m.group(3), 16))); continue
        m = re.match(r'path-node raw=(\S+)', l)
        if m and proto == DP: cur['path'].append(m.group(1)); continue
        m = re.match(r'image-file-path-node raw=(\S+)', l)
        if m: cur['file'].append(m.group(1))
    return handles


def label(handles):
    names, seen = {}, defaultdict(int)
    for hid, h in handles.items():
        if h['path']: n = 'dp:' + '/'.join(h['path'])
        elif h['file']: n = 'img:' + '/'.join(h['file'])[:120]
        else: n = 'anon:' + ','.join(sorted(NAMES.get(p, p[:8]) for p in h['protos']))
        seen[n] += 1; names[hid] = n + (f'#{seen[n]}' if seen[n] > 1 else '')
    names['0000000000000000'] = '-'
    return names


def facts(path):
    handles = parse(path); names = label(handles); out = set()
    for hid, h in handles.items():
        for p, opens in h['protos'].items():
            pn = NAMES.get(p, p)
            out.add(f'{names[hid]} HAS {pn}')
            for a, c, attr in opens:
                if attr == 1: continue   # GetProtocol/HandleProtocol noise
                out.add(f'{names[hid]} {pn} OPENED-BY {names.get(a, "?" + a)} ctl={names.get(c, "?" + c)} attr={attr:#x}')
    return out


a, b = facts(sys.argv[1]), facts(sys.argv[2])
print(f'only in {sys.argv[1]} ({len(a - b)}):'); [print('  -', x) for x in sorted(a - b)]
print(f'only in {sys.argv[2]} ({len(b - a)}):'); [print('  +', x) for x in sorted(b - a)]
