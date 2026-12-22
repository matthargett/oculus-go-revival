"""Extract unchanged end-to-end test bodies from the exact Dawn release."""
import hashlib, pathlib, re, urllib.request
source = "https://raw.githubusercontent.com/google/dawn/8160642ae8abc4f428f909e7d8aecfda7bd05dcb/src/dawn/tests/end2end/"
files = {
    'BasicTests': '635c711a62710e396f439c3e2db1d99b6a119709139429e571cc178781b9d70f',
    'BufferTests': '52dc832cfa619a6e119d6d85a01a08aee0f4ad61ecb2b564d29a14dba4d374a0',
    'QueueTests': '78d8cde881d837613d94dc896639fe574bafb437b1987bb3f5168f6a7c4083d9'
}
cases = {
    'BasicTests': 'QueueWriteBuffer QueueWriteBufferError',
    'BufferMappingTests': '''
      MapRead_Basic MapRead_ZeroSized MapRead_NonZeroOffset MapRead_Twice
      MapRead_MultipleMappedRange MapRead_Large MapReadWithoutCopyDst
      MapWrite_Basic MapWrite_BasicRange MapWrite_ZeroSized MapWrite_NonZeroOffset
      MapWrite_Twice MapWrite_TwicePreserve MapWrite_TwiceRangeOverlap
      MapWrite_MultipleMappedRange MapWrite_Large MapWriteWithoutCopyDst
      MapWrite_ZeroSizedTwice RegressChromium1421170''',
    'BufferMappedAtCreationTests': '''
      ZeroSized ZeroSizedMappableBuffer ZeroSizedErrorBuffer GetMappedRange GetMappedRangeZeroSized''',
    'QueueTests': 'GetQueueSameObject',
    'QueueWriteBufferTests': '''
      SmallDataAtZero ZeroSized SetTwice SmallDataAtOffset LargeWriteBuffer
      LargeWriteBufferNonMultipleOf8'''
}
output = pathlib.Path("cts")
output.mkdir(exist_ok=True)
text = ""
for name, expected in files.items():
    path = output / (name + ".cpp")
    if not path.exists():
        path.write_bytes(urllib.request.urlopen(source + path.name,timeout=60).read())
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError(f"unexpected hash of {path}")
    text += path.read_text()
body = text[:text.index("#include")]
runs = ""
for group, names in cases.items():
    for name in names.split():
        match = re.search(rf"^TEST_P\({group}, {name}\) {{.*?^}}", text, re.M | re.S)
        if match is None:
            raise ValueError(name)
        body += match.group() + "\n"
        runs += f'run("{group}.{name}", &Fixture::{group}_{name});\n'
(output / 'cases.h').write_text(body)
(output / 'runs.h').write_text(runs)
