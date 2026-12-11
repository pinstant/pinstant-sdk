"""Run actual libpin assigned-player and raw ABI regressions."""
import os,subprocess,tempfile,shlex
from pathlib import Path
root=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="player-input-") as d:
 for name,sources in [("raw",["tests/host/test_input_player.c"]),("runtime",["tests/host/test_player_runtime.c","runtime/libpin/input.c"])]:
  exe=Path(d)/(name+".exe")
  subprocess.run([os.environ.get("CC","clang"),"-O1","-g","-Wall","-Wextra","-Werror",*shlex.split(os.environ.get("SANITIZE","")),"-I"+str(root/"include"),*map(lambda s:str(root/s),sources),"-o",str(exe)],check=True)
  subprocess.run([str(exe)],check=True)
