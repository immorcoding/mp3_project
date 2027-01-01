"""首次初始化的可选标记必须经 FTL 与 FatFs 验真，检查期间只读。"""
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def run(*args, success=True):
    result = subprocess.run([sys.argv[1], *args], cwd=root)
    if result.returncode != (0 if success else 1):
        raise RuntimeError(f"{args}: {result.returncode}")


def snapshot():
    data = (root / "ftl-1-data-90C01000.bin").read_bytes()
    headers = (root / "ftl-2-headers-90BFF000.bin").read_bytes()
    if len(data) != 0x13FE000 or len(headers) != 8192:
        raise RuntimeError("镜像片段长度错误")
    return headers + data


with TemporaryDirectory() as tmp:
    root = Path(tmp) / "marked"
    root.mkdir()
    run("--export-books-test")
    run("--export-books-test", success=False)
    image = root / "readback.bin"
    data = snapshot()
    marker = b"Books 0.11.0 A/B/C\r\n"
    print("BOOKTEST.TXT sha256", hashlib.sha256(marker).hexdigest())
    if marker not in data:
        raise RuntimeError("缺少文件内容")
    for sample, ok in ((data, True), (data[:-1], False), (data + b"!", False),
                       (bytes(8192) + data[8192:], False),
                       (data.replace(marker, b"x" * len(marker)), False)):
        image.write_bytes(sample)
        run("--verify-books-test", image.name, success=ok)
        if image.read_bytes() != sample:
            raise RuntimeError("回读镜像被修改")
    root = Path(tmp) / "empty"
    root.mkdir()
    run("--export-empty")
    (root / image.name).write_bytes(snapshot())
    run("--verify-books-test", image.name, success=False)
