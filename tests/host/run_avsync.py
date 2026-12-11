"""Synthetic sample verification; does not play sound or contact a console."""
import pathlib, subprocess
root=pathlib.Path(__file__).resolve().parents[2];out=root/'build/avsync-host';out.mkdir(parents=True,exist_ok=True)
subprocess.run(['clang','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fsanitize-trap=undefined','-I'+str(root/'samples/avsync/src'),str(root/'tests/host/avsync/check.c'),str(root/'samples/avsync/src/timeline.c'),'-o',str(out/'check.exe')],check=True)
subprocess.run([str(out/'check.exe')],check=True,timeout=30)
# Also exercise the production app and actual SDK C wrappers with fake devices.
subprocess.run(['clang','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-D_CRT_SECURE_NO_WARNINGS','-fsanitize=undefined','-fsanitize-trap=undefined','-I'+str(root/'include'),'-I'+str(root/'samples/avsync/src'),str(root/'tests/host/avsync/device_tour.c'),str(root/'samples/avsync/src/main.c'),str(root/'samples/avsync/src/timeline.c'),str(root/'runtime/libpin/audio.c'),str(root/'runtime/libpin/gfx.c'),str(root/'runtime/libpin/font8x8.c'),'-o',str(out/'device-tour.exe')],check=True)
subprocess.run([str(out/'device-tour.exe')],check=True,timeout=30)
