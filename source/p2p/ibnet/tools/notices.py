"""Writes the ibr_net.dll part of THIRD-PARTY-NOTICES.txt from the crates it is built from.

    cargo metadata --format-version 1 --filter-platform i686-pc-windows-gnu > meta.json
    python3 tools/notices.py meta.json > notices.txt

Every crate is listed with the licence used: MIT where the crate offers it, otherwise its own. The licence texts
that come with those crates follow, each once, naming the crates it covers.
"""
import json, os, sys

meta = json.load(open(sys.argv[1]))
pk = {p['id']: p for p in meta['packages']}
nodes = {n['id']: n for n in meta['resolve']['nodes']}
root = meta['resolve']['root']
seen, stack = set(), [root]
while stack:                                  # normal (linked) dependencies only, not build tools or tests
    i = stack.pop()
    if i in seen: continue
    seen.add(i)
    for d in nodes[i]['deps']:
        if any(k['kind'] is None for k in d['dep_kinds']): stack.append(d['pkg'])
crates = sorted((pk[i] for i in seen if i != root), key=lambda p: (p['name'], p['version']))

def chosen(lic):
    opts = lic.replace('(', '').replace(')', '').replace('/', ' OR ')
    if ' AND ' in opts: return opts             # every part applies
    parts = [o.strip() for o in opts.split(' OR ')]
    return 'MIT' if 'MIT' in parts else parts[0]

def licence_files(p):
    d = os.path.dirname(p['manifest_path']); out = []
    for f in sorted(os.listdir(d)):
        u = f.upper()
        if u.startswith(('LICENSE', 'LICENCE', 'COPYING', 'NOTICE')) and os.path.isfile(os.path.join(d, f)): out.append(os.path.join(d, f))
    return out

texts = {}                                    # text -> crates
print('ibr_net.dll (online play: the world list, invite codes and P2P connections) is built')
print('from the following Rust crates, each used under the licence shown.')
print()
for p in crates:
    lic = chosen(p.get('license') or 'see its licence file')
    print('  %s %s  (%s)' % (p['name'], p['version'], lic))
    if lic == 'MIT': continue
    for f in licence_files(p):
        u = os.path.basename(f).upper()
        if 'MIT' in u and 'MIT' not in lic: continue
        if 'APACHE' in u and 'Apache' not in lic: continue
        t = open(f, encoding='utf-8', errors='replace').read().strip()
        texts.setdefault(t, []).append('%s %s' % (p['name'], p['version']))
print()
print('-------------------------------------------------------------------')
print('MIT licence (the crates above marked MIT; each crate\'s copyright')
print('holders are named in its own licence file and Cargo.toml)')
print('-------------------------------------------------------------------')
print('''Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.''')
for t, who in texts.items():
    print()
    print('-------------------------------------------------------------------')
    print('Licence text of: ' + ', '.join(who))
    print('-------------------------------------------------------------------')
    print(t)
