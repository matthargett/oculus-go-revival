# SPDX-License-Identifier: Apache-2.0
import sys, re, collections, json
# Classify a run-cts -log file. A "data" failure is a readback mismatch, which the fake kernel
# always produces (nothing is rendered), so it carries no driver information.
path = sys.argv[1]
text = open(path, errors='replace').read()
head = re.compile(r'(webgpu:[^\n]*?) \[(pass|fail|skip|crash|timeout|abort|error|warn)\][ \t]*\n')
marks = list(head.finditer(text))
cases = []
for k, m in enumerate(marks):
    body = text[m.end(): marks[k+1].start() if k+1 < len(marks) else len(text)]
    cases.append({'name': m.group(1), 'status': m.group(2), 'text': body.split('\n')[:400]})
DATA = re.compile(r'unexpected contents|expected ==|did not match|was not within|Expected|expected:|not equal|!==|to be|got |Mismatch|differ', re.I)
def kind(c):
    if c['status'] != 'fail': return c['status']
    msgs = [t.strip() for t in c['text'] if re.match(r'\s+- ', t)]
    body = '\n'.join(c['text'])
    if re.search(r'VK_ERROR|vk[A-Z]\w+ failed|Internal error|internal error|DeviceLost|device lost|device is lost|out of memory|OutOfMemory', body, re.I): return 'fail-driver-error'
    if not body.strip(): return 'fail-no-text'
    if re.search(r'act\. |exp\. |unexpected contents|expected ==|compute pipeline ran', body): return 'fail-data'
    if any('EXCEPTION' in m or 'VALIDATION FAILED' in m or 'Unexpected validation error' in m or 'unhandled' in m.lower() for m in msgs): return 'fail-exception'
    if any('EXPECTATION FAILED' in m for m in msgs): return 'fail-data'
    return 'fail-other'
count = collections.Counter(); by = collections.defaultdict(list)
for c in cases:
    k = kind(c); count[k] += 1; by[k].append(c)
print(len(cases), 'cases', dict(count))
area = collections.defaultdict(collections.Counter)
for c in cases: area[':'.join(c['name'].split(':')[:2]).rsplit(',',1)[0]][kind(c)] += 1
if '--areas' in sys.argv:
    for a in sorted(area): print(' ', a, dict(area[a]))
for k in ('crash', 'timeout', 'fail-driver-error', 'fail-exception', 'fail-other'):
    sig = collections.Counter()
    ex = {}
    for c in by.get(k, []):
        body = [t.strip() for t in c['text'] if t.strip()]
        first = next((t for t in body if re.search(r'VK_ERROR|failed|Internal|lost|EXCEPTION|VALIDATION|RIGCRASH|Error', t)), body[0] if body else '')
        s = re.sub(r'0x[0-9a-f]+|\d+', 'N', first)[:150]
        sig[s] += 1; ex.setdefault(s, c['name'])
    if sig:
        print('==', k)
        for s, n in sig.most_common(12): print('  %5d  %s\n         e.g. %s' % (n, s, ex[s][:150]))
if '--json' in sys.argv:
    json.dump({k: [c['name'] for c in v] for k, v in by.items() if k not in ('pass','skip','fail-data')}, open(sys.argv[sys.argv.index('--json')+1], 'w'))
