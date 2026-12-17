"""Build one Pinstant API 4 framebuffer game archive for Pi 400, PS101 and PC64."""
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys

PIN = [sys.executable, "-B", Path(__file__).with_name("pin.py")]


def encode(elf, game):
    data = elf.read_bytes()
    identity = game["id"].encode()
    if (data[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<HH",data,16) != (3,183)
            or len(identity) >= 64 or b"\0" in identity):
        raise ValueError("Expected an AArch64 PIE and a short game ID")
    entry, ph, sh = struct.unpack_from("<QQQ",data,24)
    stride, num, secsize, sections = struct.unpack_from("<4H",data,54)
    if stride != 56 or secsize != 64 or not sections:
        raise ValueError("Missing ELF headers")
    image = bytearray()
    memory = 0
    for i in range(num):
        kind, _, pos, addr, _, size, mem, _ = struct.unpack_from("<II6Q",data,ph+i*stride)
        if kind != 1:
            continue
        memory = max(memory,addr+mem)
        if size > mem or memory > 96<<20 or pos+size > len(data):
            raise ValueError("Invalid load segment")
        if size:
            image.extend(bytes(max(0,addr+size-len(image))))
            image[addr:addr+size] = data[pos:pos+size]
    if entry%4 or entry+4 > len(image):
        raise ValueError("Invalid entry")
    rel = bytearray()
    for i in range(sections):
        _, kind, flags, _, pos, size, _, _, _, step = struct.unpack_from("<II4QII2Q",data,sh+i*secsize)
        if not flags & 2:
            continue
        if kind in (9,19):
            raise ValueError("Unsupported relocation section")
        if kind != 4:
            continue
        if step != 24 or size%step or pos+size > len(data):
            raise ValueError("Invalid relocation table")
        for offset, info, value in struct.iter_unpack("<QQq",data[pos:pos+size]):
            if info != 1027 or offset+8 > memory or not 0 <= value <= memory:
                raise ValueError("Expected in-image R_AARCH64_RELATIVE")
            rel.extend(struct.pack("<II",offset,value))
    image.extend(bytes(-(len(rel)+len(image))%16))
    total = 96+len(rel)+len(image)+256
    if not 896 <= total <= 8<<20:
        raise ValueError("Executable outside player budget")
    header = struct.pack("<4s7I64s",b"PCT3",total,game["version"],2,entry,len(image),
                         max(memory,len(image)),len(rel)//8,identity)
    body = header+rel+image
    signature = subprocess.check_output(["openssl","dgst","-sha256","-sign",os.environ["PIN_CART_KEY"]],
                                        input=body)
    if len(signature) != 256:
        raise ValueError("Expected RSA-2048")
    return body+signature


def package(project, dest, version, release):
    """Build in a disposable project copy, preserving the SDK's staged files."""
    cfg = json.loads((project/"pin.json").read_text())
    game = cfg["manifest"]
    if game.get("permissions") or game.get("type","game") != "game" or "requires" in game:
        raise ValueError("Expected a native game without additional permissions")
    game.update(version=version,version_name=release)
    (project/"pin.json").write_text(json.dumps(cfg))
    subprocess.run([*PIN,"build",project],check=True)
    stage = project/"build/pkg"
    cart = project/"cart"
    cart.mkdir()
    code = "content/game.pcart"
    (cart/"content").mkdir()
    (cart/code).write_bytes(encode(stage/"game.elf",game))
    from embedded import compile_game, bundle
    elves = {t: project/f"build/cart-{t}.elf" for t in (1,3)}
    for target, path in elves.items():
        compile_game(project,target,path)
    (cart/"content/embedded.pce").write_bytes(bundle(game,stage,elves))
    assets = [{"from":"content","to":"content"}]
    for item in stage.iterdir():
        if item.name in ("manifest.json","game.elf"):
            continue
        target = cart/item.name
        if item.is_dir():
            shutil.copytree(item,target)
        else:
            shutil.copyfile(item,target)
        if item.name != "media":
            assets.append({"from":item.name,"to":item.name})
    game.update(type="game",requires=dict(format="pinstant",format_api=4),content=[code])
    (cart/"pin.json").write_text(json.dumps(dict(sdk="1.0.0",sdk_min="1.0.0-rc18",
                                                manifest=game,build=dict(data=assets))))
    subprocess.run([*PIN,"package",cart],check=True)
    name = f"{game['id']}-{version}.tar.zst"
    shutil.copyfile(cart/"dist"/name,dest/name)
