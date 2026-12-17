"""Authenticated PC64 deployment client. Standard library only."""
import hashlib
import hmac
import os
from pathlib import Path
import socket
import struct
import time
import zipfile

PORT = 7801
TAG = b'PINSTANT-PC64-APPLICATION-v1\0'
MAX_IMAGE = 64 << 20
STATUS, TRIAL, CONFIRM, REVERT = range(4)
CART_PUT, CART_HOME, CART_FIRST, CART_SECOND = range(4,8)
CART_COMMAND = 8


def digest(key, data):
    return hmac.digest(key, data, 'sha256')


def exact(sock, n):
    data = bytearray()
    while len(data) < n:
        part = sock.recv(n - len(data))
        if not part:
            raise ConnectionError("PC closed the connection")
        data.extend(part)
    return bytes(data)


def discover(key, port=PORT, destination='255.255.255.255'):
    nonce = os.urandom(16)
    packet = b'PCFIND01' + nonce
    expected = b'PCHERE01' + nonce
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        for _ in range(3):
            sock.sendto(packet + digest(key, packet), (destination, port))
            end = time.monotonic() + 1
            while time.monotonic() < end:
                sock.settimeout(max(.01, end-time.monotonic()))
                try:
                    reply, sender = sock.recvfrom(128)
                except socket.timeout:
                    break
                if hmac.compare_digest(reply, expected + digest(key, expected)):
                    return sender[0]
    raise TimeoutError("no paired PC answered. Use --host ADDRESS before pc with the IP displayed on the TV")


def read_image(path):
    path = Path(path)
    if path.suffix.lower() == '.zip':
        with zipfile.ZipFile(path) as archive:
            info = archive.getinfo('EFI/PINSTANT/BASE.EFI')
            if info.file_size > MAX_IMAGE:
                raise ValueError("oversized PC image")
            data = archive.read(info)
    else:
        if path.stat().st_size > MAX_IMAGE:
            raise ValueError("oversized PC image")
        data = path.read_bytes()
    pe = int.from_bytes(data[60:64], 'little')
    if (len(data) < 4096 or data[:2] != b'MZ' or data[pe:pe+6] != b'PE\0\0\x64\x86'
            or data[pe+24:pe+26] != b'\x0b\x02' or data[pe+92:pe+94] != b'\x0a\0'
            or TAG not in data):
        raise ValueError("expected a PC64 LAN kit or EFI/PINSTANT/BASE.EFI")
    return data


def exchange(address, key, op=STATUS, image=None, expected=None, timeout=20):
    with socket.create_connection(address, timeout=timeout) as sock:
        greeting = exact(sock, 112)
        if (greeting[:8] != b'PCNET001' or
                not hmac.compare_digest(greeting[80:], digest(key, greeting[:80]))):
            raise ValueError("PC authentication failed. Check the paired key and address.")
        nonce = greeting[8:40]
        current = greeting[40:72]
        flags, generation = struct.unpack_from('<II', greeting, 72)
        state = dict(hash=current.hex(), ready=bool(flags & 1), trial=bool(flags & 2),
                     busy=bool(flags & 4), generation=generation)
        if flags & 8:
            state.update(store=('offline', 'loading', 'ready', 'error')[(flags >> 4) & 3],
                         store_results=flags >> 16)
        if flags & 128:
            state['library'] = flags >> 8
        if op in (CART_PUT,CART_HOME,CART_FIRST,CART_SECOND) and 'library' not in state:
            raise ValueError("PC is not running the cartridge library")
        if expected and expected != current:
            raise ValueError("running build changed before confirmation")
        if op==CART_COMMAND and not (flags&64 or (flags&16 and not flags&8)):
            raise ValueError("PC dashboard lacks signed cartridge support")
        if op != STATUS and (not state['ready'] or (state['busy'] and op!=CART_COMMAND)):
            raise ValueError("return to the PC dashboard first")
        if op == TRIAL and state['trial']:
            raise ValueError("confirm or revert the active trial first")
        if op in (CONFIRM, REVERT) and not state['trial']:
            raise ValueError("no active trial")
        payload = image or b''
        sha = hashlib.sha256(payload).digest() if op in (TRIAL,CART_PUT,CART_COMMAND) else current
        request = struct.pack('<II32s', op, len(payload), sha)
        sock.sendall(request + digest(key, nonce + request))

        def reply(expected_code):
            block = exact(sock, 64)
            if not hmac.compare_digest(block[32:], digest(key, nonce + block[:32])):
                raise ValueError("invalid PC response signature")
            code = block[:32].rstrip(b'\0').decode('ascii')
            if expected_code is None:
                return code
            if code != expected_code:
                raise ValueError(f"PC declined request ({code})")

        if op in (TRIAL,CART_PUT,CART_COMMAND):
            reply("READY")
            sock.sendall(payload)
            if op==CART_COMMAND:
                return reply(None)
            reply("STARTING" if op==TRIAL else "LOADED")
        elif op in (CART_HOME,CART_FIRST,CART_SECOND):
            reply("SELECTED")
        else:
            reply({STATUS: 'OK', CONFIRM: 'CONFIRMED', REVERT: 'REVERTING'}[op])
        return state


def wait_for(address, key, trial, expected=None, timeout=60):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        time.sleep(.6)
        try:
            status = exchange(address, key, timeout=3)
        except OSError:
            continue
        if (status['ready'] and status['trial'] == trial and
                (expected is None or status['hash'] == expected.hex())):
            return status
    raise TimeoutError("could not verify the requested PC build. Check pc status before retrying.")


def run(a):
    try:
        path = Path(a.key or os.getenv('PINCTL_PC_KEY') or Path.home()/'.config/pinstant/pc64.key')
        if not path.is_file():
            raise ValueError(f'no paired PC key at {path}')
        key = path.read_bytes()
        if len(key) != 32:
            raise ValueError('wrong PC key length')
        host = a.host or os.getenv('PINCTL_PC_HOST')
        if not host:
            host = discover(key, a.port)
        address = (host, a.port)
        if a.action == 'deploy':
            if not a.image:
                raise ValueError("supply the new PC LAN ZIP or BASE.EFI")
            data = read_image(a.image)
            target = hashlib.sha256(data).digest()
            print(f'Sending {len(data)} bytes for trial {target.hex()[:12]}', flush=True)
            exchange(address, key, TRIAL, data, timeout=a.timeout)
            state = wait_for(address, key, True, target)
            if not a.trial:
                print("New dashboard online. Confirming to the boot volume.", flush=True)
                exchange(address, key, CONFIRM, expected=target, timeout=a.timeout)
                state = wait_for(address, key, False, target)
        elif a.image or a.trial:
            raise ValueError("image and --trial apply only to deploy")
        elif a.action == 'revert':
            exchange(address, key, REVERT, timeout=a.timeout)
            state = wait_for(address, key, False)
        elif a.action == 'confirm':
            before = exchange(address, key, CONFIRM, timeout=a.timeout)
            state = wait_for(address, key, False, bytes.fromhex(before['hash']))
        else:
            state = exchange(address, key, timeout=a.timeout)
        mode = 'trial in RAM' if state['trial'] else 'confirmed' if state['generation'] else 'base'
        place = 'busy' if state['busy'] else 'dashboard' if state['ready'] else 'starting'
        if 'library' in state:
            bits = state['library']
            game = ('library','Dusk Run','Starfall','unknown')[(bits >> 4) & 3]
            place = f'{game}   carts {(bits & 1) + ((bits >> 1) & 1)}/2   launches {bits >> 8}'
        print(f"{host}   {mode}   {place}   generation {state['generation']}   {state['hash']}")
        if 'store' in state:
            print(f"Default Store   {state['store']}   {state['store_results']} results")
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as exc:
        raise SystemExit(f'pinctl pc: {exc}') from exc
