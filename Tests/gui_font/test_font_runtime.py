"""用生产打包器生成当前包和上一版包，经真正的启动入口核验资源和字体。"""

import binascii
import json
import struct
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
MAKER = ROOT / "Tools" / "package_maker"
sys.path.insert(0, str(MAKER))

from main import generate_project_package


def main() -> None:
    """对 v5 只保留曲名字体，对 v6 使用正式工程配置。"""

    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        config = MAKER / "resource_pack.json"
        generate_project_package(ROOT, config, work / "new")
        old = json.loads(config.read_text(encoding="utf-8"))
        old["resources"] = [item for item in old["resources"] if item["id"] <= 5]
        old["package_version"] = 5
        (work / "old.json").write_text(json.dumps(old), encoding="utf-8")
        generate_project_package(ROOT, work / "old.json", work / "old")
        # 包头与数据 CRC 均正确，分别考验解码器的 cmap 校验和 Resource 的目标容量。
        damaged = bytearray((work / "new/resource_pack.bin").read_bytes())
        for index, pixels in ((7, 18), (8, 20)):
            entry = 0x40 + index * 40
            offset, length = struct.unpack_from("<II", damaged, entry + 16)
            if pixels == 18:
                struct.pack_into("<I", damaged, offset + 48 + 8, 0)
            else:
                length = 0x170001
                damaged.extend(bytes(0x180000 + offset - len(damaged)))
                struct.pack_into("<I", damaged, entry + 20, length)
                struct.pack_into("<I", damaged, 12, len(damaged))
            struct.pack_into("<I", damaged, entry + 24, binascii.crc32(damaged[offset:offset + length]))
        struct.pack_into("<I", damaged, 0xffc, binascii.crc32(damaged[:0xffc]))
        (work / "fault.bin").write_bytes(damaged)
        subprocess.run([sys.argv[1], "new/resource_pack.bin", "old/resource_pack.bin", "fault.bin"],
                       cwd=work, check=True)


if __name__ == "__main__":
    main()
