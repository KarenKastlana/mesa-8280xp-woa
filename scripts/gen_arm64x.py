"""Link Mesa 26.3.1 ARM64X using the two Meson build trees."""
import json
import re
import shlex
import shutil
import subprocess as sp
import sys
from pathlib import Path


def link_inputs(build, dest):
    raw = sp.check_output(['ninja', '-C', build, '-t', 'compdb', '-x', 'cpp_LINKER_RSP'])
    command = next(x['command'] for x in json.loads(raw)
                   if x['output'].replace('\\', '/') == 'src/freedreno/vulkan/vulkan_freedreno.dll')
    args = [a.strip('"') for a in shlex.split(command, posix=False)
            if a.strip('"') not in ('-Wl,-Bsymbolic', '-Wl,-Bstatic', '-Wl,-Bdynamic')]
    args.append(f'/linkreprofullpathrsp:{dest}')
    tmp = build / 'repro_gen.rsp'
    tmp.write_text(sp.list2cmdline(args[1:]), encoding='utf-8')
    sp.run([args[0], f'@{tmp}'], cwd=build, check=True)
    return dest.read_text(encoding='utf-8-sig')


def implementations(rsp):
    # ARM64EC uses # for C and $$h in decorated C++ names. Ignore weak
    # aliases to address zero. Mesa's A6XX/A7XX/A8XX enum values are 6/7/8.
    inputs = [line.strip('"').removeprefix('/wholearchive:') for line in rsp.splitlines()
              if line.endswith(('.obj"', '.a"'))]
    symbols = sp.check_output(['llvm-nm', '--defined-only', *inputs], text=True, errors='replace')
    names = set()
    for name in re.findall(r'^[0-9a-fA-F]+ T (\S+)', symbols, re.M):
        template = re.match(r'\?\?\$(\w+)@\$0([567])@@\$\$h', name)
        if template:
            names.add(f'{template[1]}<A{int(template[2])+1}XX>')
        elif name.startswith('#'):
            names.add(name[1:])
        elif name.startswith('?') and '@@$$h' in name:
            names.add(name[1:].split('@')[0])
    required = {'tu_CreateInstance', 'tu_CreateDevice', 'tu_CmdDraw<A6XX>',
                'vk_common_CreateSamplerYcbcrConversion'}
    if not required <= names:
        raise RuntimeError(f'ARM64EC implementations missing: {required - names}')
    return names


def fix_tables(ec, out, rsp):
    # Clang weak entrypoints can hide the ARM64EC implementation. Bind
    # implemented functions strongly, retaining nulls for optional entries.
    names = implementations(rsp)
    archives = {}
    expected = {'tu_entrypoints.cc', 'vk_common_entrypoints.c',
                'wsi_common_entrypoints.c', 'vk_cmd_enqueue_entrypoints.c'}
    db = json.loads((ec / 'compile_commands.json').read_text(encoding='utf-8'))
    for entry in db:
        src = ec / entry['file']
        if src.name not in expected:
            continue
        expected.remove(src.name)
        obj = ec / entry['output']
        code = src.read_text(encoding='utf-8').replace('#define VK_ENTRY_USE_WEAK 1', '')
        code, count = re.subn(r'(?m)^(\s*\.\w+ = )(\w+(?:<A\dXX>)?),',
                              lambda m: m[0] if m[2] in names else m[1] + '0,', code)
        if not count or (src.name == 'tu_entrypoints.cc' and '.CreateInstance = tu_CreateInstance,' not in code):
            raise RuntimeError(f'Unexpected Mesa entrypoint format in {src}')
        (out / src.name).write_text(code, encoding='utf-8')
        cmd = entry['command'].replace(entry['file'], f'"{out / src.name}"')
        cmd = cmd.replace(entry['output'], f'"{out / obj.name}"')
        cmd = re.sub(r'"/Fd[^"]+"|"/showIncludes"', '', cmd)
        if str(out / obj.name) not in cmd or str(out / src.name) not in cmd:
            raise RuntimeError(f'Cannot redirect compilation of {src}')
        sp.run(cmd, cwd=ec, check=True)
        if obj.parent.name.endswith('.a.p'):
            archives.setdefault(obj.parent.with_suffix(''), []).append(out / obj.name)
        else:
            if str(obj) not in rsp:
                raise RuntimeError(f'Missing object {obj}')
            rsp = rsp.replace(str(obj), str(out / obj.name))
    if expected:
        raise RuntimeError(f'Missing entrypoint tables: {expected}')
    for lib, objects in archives.items():
        if str(lib) not in rsp:
            raise RuntimeError(f'Missing archive {lib}')
        dest = out / lib.name
        shutil.copyfile(lib, dest)
        sp.run(['llvm-ar', 'r', dest, *objects], check=True)
        rsp = rsp.replace(str(lib), str(dest))
    return rsp


def main(root):
    native = root / 'turnip-msvc-arm64'
    ec = root / 'turnip-msvc-arm64ec'
    out = root / 'turnip-arm64x'
    scratch = root / 'ec-tables'
    scratch.mkdir(exist_ok=True)
    arm_rsp = root / 'arm64-full.rsp'
    fixed = scratch / 'fixed.rsp'
    link_inputs(native, arm_rsp)
    rsp = link_inputs(ec, root / 'arm64ec-full.rsp')
    fixed.write_text(fix_tables(ec, scratch, rsp), encoding='utf-8')
    exports = 'src/vulkan/vulkan_api.def'
    sp.run(['lld-link', '/dll', '/machine:arm64x', '/subsystem:console', '/opt:ref', '/opt:icf',
            f'/def:{ec / exports}', f'/defarm64native:{native / exports}',
            f'@{arm_rsp}', f'@{fixed}', '/out:vulkan_freedreno.dll'], cwd=out, check=True)
    manifest = {'file_format_version': '1.0.1', 'ICD': {
        'library_path': r'.\vulkan_freedreno.dll', 'api_version': '1.3.363', 'library_arch': '64'}}
    (out / 'turnip_icd.json').write_text(json.dumps(manifest, indent=4) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
