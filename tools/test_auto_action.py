"""Native check of "Action commands always perfect" (runtime/hle/cheats_smrpg.c rt_cheat_push_button, issue #26).
Compiles the real function with tools/test_auto_action.c and checks the press lands in the perfect window of a
CommandPush (+0x1c..+0x20, both ends included), with the success window (+0x14..+0x18) as fallback for commands that
have no perfect window (Super Jump's landings). With the old code (pressing on the success window's first frame) the
normal-attack cases fail. No game files or player settings are used."""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
cc = shlex.split(os.environ.get('CC', 'clang'))
if shutil.which(cc[0]) is None:
    for candidate in ['C:/msys64/ucrt64/bin/clang.exe', 'C:/msys64/ucrt64/bin/clang']:
        if os.path.exists(candidate):
            cc = [candidate]
            break

with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / ('auto-action-test.exe' if os.name == 'nt' else 'auto-action-test')
    subprocess.run(cc + ['-std=gnu11', '-Wall', '-Wextra', '-Iruntime',
                          'runtime/hle/cheats_smrpg.c', 'tools/test_auto_action.c', '-o', str(exe)],
                   cwd=ROOT, check=True)
    subprocess.run([str(exe)], cwd=ROOT, check=True)
