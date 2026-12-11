"""LLVM response files must preserve arguments and outlive their child. MIT."""
import importlib.util
import pathlib
import shutil
import subprocess
from unittest.mock import patch
import unittest
import tempfile
SDK = pathlib.Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('pin_response_test', SDK/'tools/pin.py')
pin = importlib.util.module_from_spec(spec);spec.loader.exec_module(pin)

def test_threshold_and_quoting():
    assert not pin.needs_response_file(['clang', 'tiny'], True)
    assert pin.needs_response_file(['clang', '\U0001f3b5'*13000], True)
    assert not pin.needs_response_file(['clang', 'x'*40000], False)
    assert pin.response_text(['', 'a b', 'C:\\a\\', 'a"b']) == '""\n"a b"\n"C:\\\\a\\\\"\n"a\\"b"\n'
    with unittest.TestCase().assertRaises(ValueError):pin.response_text(['a\0b'])

def test_actual_llvm_arguments_and_cleanup(tmp_path):
    cc = shutil.which('clang')
    if not cc:raise unittest.SkipTest('LLVM unavailable')
    src = tmp_path/'spaces é.c';src.write_text('TEXT\n',encoding='utf-8')
    cmd = [cc,'-E','-P','-x','c','-DTEXT="space é back\\\\slash quote\\"end"',str(src)]
    expected = subprocess.run(cmd,capture_output=True,check=True).stdout
    real_run = subprocess.run;seen=[]
    def invoke(command):
        rsp = pathlib.Path(command[-1][1:]);seen.append(rsp)
        assert rsp.is_file() and command[1]=='--rsp-quoting=posix'
        result=real_run(command,capture_output=True,check=True)
        assert result.stdout==expected
        return result
    with patch.object(pin,'needs_response_file',return_value=True),patch.object(pin.subprocess,'run',side_effect=invoke):pin.run(cmd)
    assert seen and not seen[0].exists()

def test_failure_cleans_response(tmp_path):
    seen=[]
    def fail(command):
        seen.append(pathlib.Path(command[-1][1:]));assert seen[-1].is_file()
        return subprocess.CompletedProcess(command,7)
    with patch.object(pin,'needs_response_file',return_value=True),patch.object(pin.subprocess,'run',side_effect=fail),unittest.TestCase().assertRaises(SystemExit):pin.run(['ld.lld','a b'])
    assert not seen[0].exists()

if __name__=='__main__':
    test_threshold_and_quoting()
    with tempfile.TemporaryDirectory() as tmp:
        test_actual_llvm_arguments_and_cleanup(pathlib.Path(tmp))
        test_failure_cleans_response(pathlib.Path(tmp))
    print('Response files: thresholds, LLVM quoting, Unicode, lifetime and failure cleanup passed')
