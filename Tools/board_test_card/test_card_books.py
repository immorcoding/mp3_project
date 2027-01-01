"""板测书架的容量、编码与输出保护。"""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

import card_books


class BooksCard(unittest.TestCase):
    def test_create_only_in_new_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "one"
            card_books.generate(root, 1)
            source, = (root / "Books").rglob("*.txt")
            self.assertIn("第一章 渡口", source.read_text(encoding="utf-8"))
            with self.assertRaises(FileExistsError):
                card_books.generate(root, 0)
            self.assertTrue(source.exists())
            empty = Path(tmp) / "empty"
            card_books.generate(empty, 0)
            self.assertEqual([], list((empty / "Books").iterdir()))

    def test_full_and_overflow_cards(self):
        with tempfile.TemporaryDirectory() as tmp:
            for count in (30, 31):
                root = Path(tmp) / str(count)
                card_books.generate(root, count)
                books = root / "Books"
                manifest = json.loads((root / "manifest.json").read_text(encoding="utf-8"))
                paths = [p for p in books.rglob("*") if p.is_file()]
                self.assertEqual(count, len(paths))
                self.assertEqual(8, max(len(p.relative_to(books).parts) - 1 for p in paths))
                self.assertEqual(set(manifest), {p.relative_to(books).as_posix() for p in paths})
                self.assertEqual(count == 31, "31-超额.txt" in manifest)
                for p in paths:
                    entry = manifest[p.relative_to(books).as_posix()]
                    self.assertEqual(".txt", p.suffix.lower())
                    self.assertEqual(p.stat().st_size, entry["size"])
                    digest = hashlib.sha256()
                    with p.open("rb") as source:
                        for chunk in iter(lambda: source.read(65536), b""):
                            digest.update(chunk)
                    self.assertEqual(digest.hexdigest(), entry["sha256"])
                self.assertIn("S3 一-01", (books / "03-花开.TXT").read_text(encoding="gbk"))
                self.assertTrue((books / "02-春雨.txt").read_bytes().startswith(b"\xef\xbb\xbf"))
                volume = books / "10-万章远行.txt"
                self.assertEqual(52428800, volume.stat().st_size)
                self.assertEqual("cf4b2af48103d2a1ba5b45c94640490ce513ad6078d3a6a069c47389505f374b",
                                 manifest[volume.name]["sha256"])
                with volume.open(encoding="utf-8") as source:
                    self.assertEqual(10000, sum(line.startswith("第") for line in source))


if __name__ == "__main__":
    unittest.main()
