"""(SMRPG) Difficulty (tools/test_difficulty.c): the rounding, the limits and the fights left as they are, and the three
settings read, corrected when out of range and saved. No game files or player settings are used."""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
cc = shlex.split(os.environ.get('CC', 'clang'))
if shutil.which(cc[0]) is None:  # (SMRPG Android, as in tools/test_auto_action.py: clang may not be on the PATH)
    for candidate in ['C:/msys64/ucrt64/bin/clang.exe', 'C:/msys64/ucrt64/bin/clang']:
        if os.path.exists(candidate):
            cc = [candidate]
            # (and its directory goes on the PATH, or the test executable cannot find its DLLs when run)
            os.environ['PATH'] = str(Path(candidate).parent) + os.pathsep + os.environ.get('PATH', '')
            break
with tempfile.TemporaryDirectory() as directory:
    directory = Path(directory)
    exe = directory / ('difficulty-test.exe' if os.name == 'nt' else 'difficulty-test')
    subprocess.run(cc +
                   ['-std=gnu11', '-Iruntime', 'runtime/settings.c', 'runtime/cosmetic_colour.c', 'tools/test_difficulty.c',
                    '-o', str(exe), '-lm'], cwd=ROOT, check=True)
    ini = directory / 'test.ini'
    env = dict(os.environ, LARECOMP_SETTINGS=str(ini))
    subprocess.run([str(exe)], env=env, check=True)
    # (what the file says, the percents it means): none written, in range, out of range and between steps
    cases = [('', (100, 100, 100)),
             ('cheat_enemy_hp = 200\ncheat_enemy_attack = 50\ncheat_enemy_magic = 300\n', (200, 50, 300)),
             ('cheat_enemy_hp = 9999\ncheat_enemy_attack = -5\ncheat_enemy_magic = 0\n', (300, 50, 50)),
             ('cheat_enemy_hp = 110\ncheat_enemy_attack = 113\ncheat_enemy_magic = lots\n', (100, 125, 50))]
    for text, want in cases:
        ini.write_text(text)
        subprocess.run([str(exe), *map(str, want)], env=env, check=True)
        saved = ini.read_text()
        for name, value in zip(('hp', 'attack', 'magic'), want):
            assert f'cheat_enemy_{name} = {value}\n' in saved, (text, saved)
        subprocess.run([str(exe), *map(str, want)], env=env, check=True)  # (and what it saved reads the same)
    print(f'difficulty: arithmetic and {len(cases)} settings files passed')
