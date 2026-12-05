import json,subprocess,sys,shlex
cc=json.load(open('/home/claude/work/ui-build/compile_commands.json'))
for want in sys.argv[1:]:
    e=[c for c in cc if c['file'].endswith(want)]
    if not e: print('no entry',want); continue
    c=e[0]; cmd=shlex.split(c['command'])
    out=[]; skip=False
    for i,a in enumerate(cmd):
        if skip: skip=False; continue
        if a in('-o','-MF','-MT'): skip=True; continue
        if a in('-MD','-MMD','-c'): continue
        out.append(a)
    out+=['-fsyntax-only']
    r=subprocess.run(out,cwd=c['directory'],capture_output=True,text=True)
    errs=[l for l in r.stderr.splitlines() if 'error' in l]
    print(want,'rc',r.returncode,len(errs),'errors'); print('\n'.join(errs[:12]))
