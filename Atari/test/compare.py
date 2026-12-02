#!/usr/bin/env python3
"""Play the same random commands in the engine (ifrun) and in the original
interpreter, and compare what the game says.

  compare.py ifrun "ref command" game [...]
      e.g. compare.py build/host/ifrun2 "build/ref2/arun" ../games/closet/CLOSET.ACD

The reference gets the game's path without its extension (Alan 2), or the
whole path (-a3 mode: REFFULL=1).  Commands are made from a few common verbs
and from words the game itself printed (collected in a first run), with a
fixed seed; the clock and the random numbers are fixed in both.
"""
import os, random, re, subprocess, sys

VERBS = ['take', 'drop', 'examine', 'open', 'close', 'push', 'pull', 'look at',
         'get', 'put', 'enter', 'talk to', 'give', 'read', 'wear', 'eat',
         'search', 'unlock', 'turn on', 'climb', 'kiss', 'attack', 'listen',
         'smell', 'ask', 'go']
SIMPLE = ['look', 'inventory', 'n', 's', 'e', 'w', 'u', 'd', 'ne', 'nw', 'se',
          'sw', 'wait', 'z', 'i', 'x me', 'score', 'verbose', 'brief', 'take all',
          'drop all', 'out', 'in', 'exit']
STOP = ('quit', 'q', 'restart', 'save', 'restore', 'script', 'unscript', 'undo',
        'debug', 'exit')

def norm(text):
    return re.sub(r'\s+', ' ', text).strip()

def strip_prompts(t):
    # the reference's word wrap leaves "..." where a line is cut
    t = t.replace('...', '')
    t = re.sub(r'(^| )[@>:]( |$)', ' ', t)
    return norm(re.sub(r'(^| )[@>:]( |$)', ' ', t))

def mine(ifrun, game, cmds):
    env = dict(os.environ, IFE_TIME='1000', ASAN_OPTIONS='detect_leaks=0')
    p = subprocess.run([ifrun, game], input='\n'.join(cmds) + '\n', capture_output=True,
                       text=True, env=env, timeout=120, errors='replace')
    t = p.stdout
    t = re.sub(r'> ?\{status:[^}]*\}\n> [^\n]*\n', ' @ ', t)
    t = re.sub(r'> ?\{status:[^}]*\}\n', ' @ ', t)
    t = re.sub(r'\{[a-z/]*:[^}]*\}', '', t)
    return strip_prompts(norm(t)), p.stderr

def ref(refcmd, game, cmds):
    d, name = os.path.split(os.path.abspath(game))
    arg = name if os.environ.get('REFFULL') else os.path.splitext(name)[0]
    p = subprocess.Popen([refcmd] + os.environ.get('REFARGS', '').split() + [arg], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, cwd=d,
                         env=dict(os.environ, IFSAVE='/tmp/ifref.sav'))
    try:
        p.stdin.write(('\n'.join(cmds) + '\n').encode('latin-1', 'replace'))
        p.stdin.close()
    except BrokenPipeError:
        pass
    t = p.stdout.read(3000000).decode('latin-1')
    p.kill()
    t = re.sub(r'(?m)^> ', ' @ ', t)
    return strip_prompts(norm(t))

def words_of(text):
    return sorted({w.lower() for w in re.findall(r"[A-Za-z]{3,}", text)})

def commands(ifrun, game, n, seed):
    rnd = random.Random(seed)
    first, _ = mine(ifrun, game, SIMPLE)
    nouns = words_of(first) or ['door']
    out = []
    for _ in range(n):
        r = rnd.random()
        if r < 0.3:
            out.append(rnd.choice(SIMPLE))
        elif r < 0.75:
            out.append('%s %s' % (rnd.choice(VERBS), rnd.choice(nouns)))
        else:
            out.append('%s %s %s %s' % (rnd.choice(VERBS), rnd.choice(nouns),
                                        rnd.choice(['in', 'on', 'with', 'to', 'at']), rnd.choice(nouns)))
    out = [c for c in out if c.split()[0] not in STOP]
    return out + ['quit']

def main():
    ifrun, refcmd, games = sys.argv[1], sys.argv[2], sys.argv[3:]
    ifrun = os.path.abspath(ifrun)
    refcmd = os.path.abspath(refcmd)
    bad = 0
    for game in games:
        for seed in range(3):
            cmds = commands(ifrun, game, 120, seed)
            a, err = mine(ifrun, game, cmds)
            b = ref(refcmd, game, cmds)
            n = min(len(a), len(b))
            ok = a[:n - 150] == b[:n - 150] and n > 400
            print('%-28s seed %d  %6d chars  %s' % (os.path.basename(game), seed, n, 'ok' if ok else 'DIFFERENT'))
            if not ok:
                bad += 1
                i = next((i for i in range(n) if a[i] != b[i]), n)
                print('  mine :', a[max(0, i - 100):i + 150])
                print('  ref  :', b[max(0, i - 100):i + 150])
            if 'fatal' in err.replace('fatals=0', ''):
                print('  stderr:', err[:300])
    sys.exit(1 if bad else 0)

main()
