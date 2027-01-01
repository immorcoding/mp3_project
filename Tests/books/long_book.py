"""用板测样本的生成器写临时文件，交给主机应用测试按请求读。"""
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "Tools" / "board_test_card"))
from card_books import journey


with TemporaryDirectory() as tmp:
    with (Path(tmp) / "journey.txt").open("xb") as stream:
        stream.writelines(journey())
    subprocess.run([sys.argv[1], "journey.txt"], cwd=tmp, check=True)
