import json, subprocess, shlex, pathlib

def gen_full_rsp(build_dir, out_rsp):
    raw = subprocess.check_output(['ninja', '-C', build_dir, '-t', 'compdb', '-x', 'cpp_LINKER_RSP'], text=True)
    db = json.loads(raw)
    cmd = next(x['command'] for x in db if x['output'] == 'src/freedreno/vulkan/vulkan_freedreno.dll')
    args = shlex.split(cmd, posix=False)
    args = [a.strip('"') for a in args if a.strip('"') not in ('-Wl,-Bsymbolic', '-Wl,-Bstatic', '-Wl,-Bdynamic')]
    args.append(f'/linkreprofullpathrsp:{out_rsp}')
    rsp_tmp = pathlib.Path(build_dir) / 'repro_gen.rsp'
    rsp_tmp.write_text(' '.join(f'"{a}"' if ' ' in a else a for a in args[1:]), encoding='utf-8')
    subprocess.check_call([args[0], f'@{rsp_tmp}'], cwd=build_dir)

gen_full_rsp(r'D:\Antigravity\turnip-8cx\build\turnip-msvc-arm64', r'D:\Antigravity\turnip-8cx\build\arm64-full.rsp')
gen_full_rsp(r'D:\Antigravity\turnip-8cx\build\turnip-msvc-arm64ec', r'D:\Antigravity\turnip-8cx\build\arm64ec-full.rsp')
print('Generated full rsps successfully!')
