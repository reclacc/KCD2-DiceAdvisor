import ctypes
import json
import mmap
import pathlib
import re
import struct
import sys

dll = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "build/probe/Release/kcd2_dice_advisor.dll").resolve()
probe = ctypes.WinDLL(str(dll))
if len(sys.argv) > 2:
    class VersionData(ctypes.Structure):
        _fields_ = [
            ("abi", ctypes.c_uint32), ("version", ctypes.c_uint32),
            ("name", ctypes.c_char * 256), ("author", ctypes.c_char * 256),
            ("compatible", ctypes.c_uint32 * 16),
            ("loader", ctypes.c_uint32), ("independence", ctypes.c_uint32),
        ]

    metadata = VersionData.in_dll(probe, "KCSEPlugin_Version")
    assert ctypes.sizeof(metadata) == 592
    assert (metadata.abi, metadata.version, metadata.loader) == (1, int(sys.argv[2]), 1)
    assert metadata.name == b"KCD2 Dice Advisor"
    assert metadata.compatible[0] == 0x01050600 and metadata.independence == 0
    print("KCSE exported metadata verified")
probe.KCSEPlugin_Load.argtypes = [ctypes.c_void_p]
probe.KCSEPlugin_Load.restype = ctypes.c_bool
assert probe.KCSEPlugin_Load(None) is False
events = [json.loads(line)["event"] for line in dll.with_suffix(".jsonl").read_text().splitlines()]
assert events[-2:] == ["load_begin", "unsupported_runtime"]
print("Null KCSE rejected, diagnostic JSONL parsed")

game_root = pathlib.Path(json.loads(pathlib.Path("local.json").read_text(encoding="utf-8-sig"))["gameRoot"])
with (game_root / "Bin/Win64MasterMasterSteamPGO/WHGame.dll").open("rb") as file:
    with mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as pe:
        nt, = struct.unpack_from("<I", pe, 60)
        assert pe[nt:nt+4] == b"PE\0\0"
        machine, count, timestamp = struct.unpack_from("<HHI", pe, nt + 4)
        assert (machine, timestamp) == (0x8664, 0x6A350E20)
        optional_size, = struct.unpack_from("<H", pe, nt + 20)
        sections = nt + 24 + optional_size
        for index in range(count):
            section = sections + index * 40
            if pe[section:section+8].rstrip(b"\0") == b".text":
                vsize, rva, rawsize, offset = struct.unpack_from("<IIII", pe, section + 8)
                break
        else:
            raise RuntimeError("Missing .text")
        source = pathlib.Path("references/KCD2-Mods/theatrical/autodice/src/autodice.cpp").read_text(encoding="utf8")
        signatures = dict(re.findall(r'static const char\* (SIG_\w+)\s*=\s*"([^"]+)"', source))
        for name in ("UPDATE", "GATE", "GETMODEL", "CURPM", "COLLECT", "TURNPTS", "TOTAL", "PLAYERS", "TARGET", "WEIGHTS"):
            pattern = b"".join(b"." if token.startswith("?") else re.escape(bytes.fromhex(token))
                               for token in signatures["SIG_" + name].split())
            matches = list(re.compile(b"(?=" + pattern + b")", re.S).finditer(pe, offset, offset + min(vsize, rawsize)))
            print(name, len(matches))
            assert len(matches) == 1, name
