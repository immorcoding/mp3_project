"""在全新目录生成原创 TXT 和核对清单，不访问读卡器或覆盖已有文件。"""
import argparse
import hashlib
import json
from pathlib import Path


PARAGRAPHS = (
    "傍晚的渡口安静下来。最后一只白色小船收起帆，岸边的灯一盏一盏地亮了。",
    "石阶一共二十七级。我从最下面往上数，数到十一的时候，听见身后有人喊我的名字。",
    "原来是多年前那个借走地图的旅人。他带回了一个纸包，里面装着一把种子。",
    "“你看，”他摊开手说，“只要春天再来一次，这一片空地就能开出花来。”",
)


def short_story(tag):
    lines = []
    for number, title in zip("一二三四", ("渡口", "种子", "春雨", "花开")):
        lines.append(f"第{number}章 {title}")
        for i in range(10):
            lines.append(f"　　{tag} {number}-{i + 1:02} {PARAGRAPHS[i % 4]}")
    return "\r\n".join(lines)


def journey():
    """逐章生成 50 MiB 书，章首恰好位于全书长度的万分位（向下取整）。"""
    size = 50 * 1024 * 1024
    for number in range(1, 10001):
        budget = size * number // 10000 - size * (number - 1) // 10000
        chapter = bytearray(f"第{number}章 远行 {number:05}\r\n".encode())
        i = 0
        while True:
            line = f"　　{number:05}/{i:02} {PARAGRAPHS[i % 4]}\r\n".encode()
            if len(chapter) + len(line) > budget - 12:
                break
            chapter.extend(line)
            i += 1
        words, dots = divmod(budget - len(chapter) - 2, 3)
        chapter.extend(("路" * words + "." * dots + "\r\n").encode())
        yield chapter


def generate(root, count):
    if count not in (0, 1, 30, 31):
        raise ValueError("书架只提供 0、1、30、31 本")
    root.mkdir(parents=True)
    books = root / "Books"
    books.mkdir()
    manifest = {}

    def add(name, content, encoding="utf-8"):
        path = books / name
        path.parent.mkdir(parents=True, exist_ok=True)
        chunks = (content.encode(encoding),) if isinstance(content, str) else content
        digest = hashlib.sha256()
        with path.open("xb") as stream:
            for chunk in chunks:
                stream.write(chunk)
                digest.update(chunk)
            manifest[name] = dict(size=stream.tell(), encoding=encoding, sha256=digest.hexdigest())

    if count:
        add("01-渡口.txt", short_story("S1"))
    if count >= 30:
        add("02-春雨.txt", short_story("S2"), "utf-8-sig")
        add("03-花开.TXT", short_story("S3"), "gbk")
        add("同名1/归途.txt", short_story("A"))
        add("同名2/归途.txt", short_story("B"))
        add("04-无章节.txt", "\n".join(f"每一行都有编号 {i:04} {PARAGRAPHS[i % 4]}" for i in range(320)))
        add("05-在没有路灯的街道上散步然后在路口遇见春天.txt", short_story("T5"))
        add("06-短篇.txt", "海风。\n落日。")
        add("07-章界.txt", "第一章　起\n第四回中既已说明，今天只谈天气。\n第二章　转\n雪停了。\n第三章　合\n终。")
        add("08-边界.txt", "A" * 4095 + "潮" + "汐" * 128 + "\r\n第二章 结束\r\n再见。")
        add("L1/L2/L3/L4/L5/L6/L7/L8/09-深处.txt", short_story("D8"))
        add("10-万章远行.txt", journey())
        for i in range(11, 29):
            add(f"{i:02}-阅读样本.txt", short_story(str(i)))
    if count == 31:
        add("31-超额.txt", "仅测试书架容量时加入。")
    (root / "manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8", newline="\n"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="尚不存在的本地暂存目录")
    parser.add_argument("--count", type=int, choices=(0, 1, 30, 31), default=30)
    args = parser.parse_args()
    try:
        generate(args.output, args.count)
    except OSError as error:
        parser.error(str(error))
    print(f"{args.count} 本，清单 {args.output / 'manifest.json'}")
