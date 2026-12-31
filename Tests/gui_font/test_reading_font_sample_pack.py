"""用正常打包器生成仅含 20 px 字库的独立样包，再交给字体主机测试。"""

from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPOSITORY_ROOT / "Tools" / "package_maker"))

from rpkc_pack import build_package


def main() -> None:
    """以完整 bin 作为唯一条目；样包不占用正式资源包版本或分区。"""

    configuration = {
        "format_version": 1,
        "header_size": 0x1000,
        "data_alignment": 0x1000,
        "metadata_alignment": 4,
        "vendor_id": 1,
        "product_id": 1,
        "package_version": 1,
        "resources": [
            {
                "id": 1,
                "name": "reading-font-sample",
                "type": "FONT",
                "version": 1,
                "data": "Resources/fonts/noto_sans_cjk_sc_20_4bpp.bin",
                "metadata": {
                    "version": 1,
                    "font_format": "LV_FONT_CONV_BIN",
                    "codepoint_encoding": "UNICODE",
                },
            },
        ],
    }

    with tempfile.TemporaryDirectory() as directory:
        sample = Path(directory) / "sample.bin"
        result = build_package(configuration, REPOSITORY_ROOT, sample, sample.with_suffix(".json"))
        print(f"20 px 样包 {result.pack_size} B，Header CRC32 0x{result.header_crc32:08X}", flush=True)
        subprocess.run([str(Path(sys.argv[1]).resolve()), str(sample)], check=True)


if __name__ == "__main__":
    main()
