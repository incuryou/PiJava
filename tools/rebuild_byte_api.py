#!/usr/bin/env python3
"""Rebuild only the reviewed Byte API; preserve all other supplied class bytes.

The ordinary full Java rebuild may emit unrelated compiler differences. This
release path requires the exact reviewed output before replacing Byte.class.
"""
import hashlib, json, re, shutil, tempfile
from pathlib import Path
import build
from generate_library_manifest import matches_reviewed_source
root=build.ROOT
source=root/'java/java/lang/Byte.java'
pins=json.loads((root/'tools/reviewed_library_sources.json').read_text())
digest=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
if not matches_reviewed_source(source.read_bytes(),pins['java/lang/Byte']):
    raise SystemExit('Byte source differs from reviewed contract; review before rebuilding')
expected=json.loads((root/'romfs/api-sets.json').read_text())['active']['files']['java/lang/Byte.class']
bridge=(root/'src/m3g_gpu_bridge.h').read_text()
manifest=(root/'src/runtime/reviewed_library_manifest.h').read_text()
for name,text in [('M3G',bridge),('intrinsics',manifest)]:
    pin=re.search(r'\{"java/lang/Byte","([0-9a-f]{64})"',text)
    if not pin or pin.group(1)!=expected:raise SystemExit(name+' Byte pin is inconsistent')
build.BUILD.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix='byte-api-',dir=build.BUILD) as d:
    out=Path(d)
    build.run('Compile reviewed Byte API',build.java_compiler(None)+[
        '-source','8','-target','8','-encoding','UTF-8','-bootclasspath',root/'romfs/classes',
        '-classpath',root/'romfs/classes','-implicit:none','-d',out,source])
    compiled=out/'java/lang/Byte.class'
    if digest(compiled)!=expected:raise SystemExit('Compiler output differs from reviewed Byte bytes; review before rebinding')
    shutil.copyfile(compiled,root/'romfs/classes/java/lang/Byte.class')
print('PASS Byte API exact reviewed output:',expected)
