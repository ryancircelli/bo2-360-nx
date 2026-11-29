# Copies the code-patch switches codegen emitted (patches_dir) into another generated tree of the same game, function
# by function, so a pack's code patches can be built in without regenerating the whole tree.
#   transplant_code_patches.py PATCHED_GENERATED_DIR TARGET_GENERATED_DIR  (target: an unpatched tree; patch numbers change when the pack does)
import re, sys, pathlib
src, dst = map(pathlib.Path, sys.argv[1:3])
reg_re = re.compile(r'#ifndef (REX_CODE_PATCH_\d+)\n.*?#endif\n', re.S)
blk_re = re.compile(r'\t// ([^\n]*)\n\tif \((rex_code_patch_\d+)\.load\(std::memory_order_relaxed\)\) \{\n(.*?)\t\} else \{\n(.*?)\t\}\n', re.S)
done = 0
for f in src.glob('*.cpp'):
    text = f.read_text()
    if 'rex_code_patch_' not in text: continue
    regs = {m.group(1): m.group(0) for m in reg_re.finditer(text)}
    for fn in re.finditer(r'DEFINE_REX_FUNC\((sub_[0-9A-F]+)\) \{\n(.*?)\n\}\n', text, re.S):
        name, body = fn.group(1), fn.group(2)
        blocks = list(blk_re.finditer(body))
        if not blocks: continue
        hits = [p for p in dst.glob('*.cpp') if f'DEFINE_REX_FUNC({name})' in p.read_text()]
        assert len(hits) == 1, (name, hits)
        t = hits[0].read_text()
        start = t.index(f'DEFINE_REX_FUNC({name})'); end = t.index('\n}\n', start)
        fb = t[start:end]
        for b in blocks:
            if b.group(0) in fb: continue  # already transplanted
            old = f'\t// {b.group(1)}\n{b.group(4)}'
            assert fb.count(old) == 1, (name, old)
            fb = fb.replace(old, b.group(0))
            key = 'REX_CODE_PATCH_' + b.group(2).rsplit('_', 1)[1]
            if key not in t[:start]:
                t = t[:start] + regs[key] + t[start:]; start += len(regs[key]); end += len(regs[key])
            done += 1
        t = t[:start] + fb + t[end:]
        if '#include <atomic>' not in t: t = '#include <atomic>\n' + t
        hits[0].write_text(t)
        print(f'{name}: {len(blocks)} switch(es) -> {hits[0].name}')
print(f'{done} patched instructions transplanted')
sys.exit(0 if done else 1)
