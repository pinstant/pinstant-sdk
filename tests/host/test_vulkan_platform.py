"""Actual SDK platform adapter with mock OS/driver edges and sanitizers."""
from pathlib import Path
import sys,subprocess,tempfile
SDK=Path(__file__).resolve().parents[2]
if sys.platform=='win32':
    p=subprocess.check_output(['wsl','-d','Ubuntu','--exec','wslpath','-u',str(Path(__file__).resolve())],text=True).strip()
    raise SystemExit(subprocess.run(['wsl','-d','Ubuntu','--exec','python3',p]).returncode)
with tempfile.TemporaryDirectory(prefix='pin-vulkan-') as tmp:
    out=Path(tmp);obj=out/'platform.o'
    flags=['-std=c11','-O1','-g','-fno-pie','-no-pie','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(SDK/'include')]
    subprocess.run(['cc',*flags,'-c',str(SDK/'runtime/libpinvulkan/platform.c'),'-o',str(obj)],check=True)
    mapping=out/'map';mapping.write_text('__pin_platform_init pin___pin_platform_init\npin_vk_present pin_pin_vk_present\nvkGetInstanceProcAddr pin_vkGetInstanceProcAddr\n')
    subprocess.run(['objcopy','--redefine-syms='+str(mapping),str(obj)],check=True)
    exe=out/'test'
    subprocess.run(['cc',*flags,str(SDK/'tests/host/test_vulkan_platform.c'),str(obj),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
print('Vulkan platform PASS: foreground init, real-fence gate, owner BO/range checks, presentation ordering and plain refusal on an OS without the GPU interface')
