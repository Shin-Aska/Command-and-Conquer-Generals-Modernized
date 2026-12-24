"""Check the shipped faction sheets without requiring a game installation or Node."""
from pathlib import Path
import re
import struct
import unittest

DATA = Path(__file__).resolve().parents[1] / "Data"
SPRITE = re.compile(
    r"MappedImage Classic4x_(\w+)\s+Texture = (\w+\.tga)\s+"
    r"TextureWidth = (\d+)\s+TextureHeight = (\d+)\s+"
    r"Coords = Left:(\d+) Top:(\d+) Right:(\d+) Bottom:(\d+)\s+"
    r"Status = NONE\s+End"
)


class ClassicHudArtTest(unittest.TestCase):
    def test_retail_sizes_and_separation(self):
        manifest = (DATA / "INI" / "ClassicFactionHud.ini").read_text(encoding="ascii")
        self.assertEqual(SPRITE.sub("", manifest).strip(), "")
        sizes, sheets = {}, {}
        for key, texture, *coords in SPRITE.findall(manifest):
            w, h, left, top, right, bottom = map(int, coords)
            self.assertNotIn(key.lower(), sizes)
            self.assertTrue(0 < left < right < w and 0 < top < bottom < h, key)
            self.assertTrue(all(n % 4 == 0 for n in (left, top, right, bottom)), key)
            sizes[key.lower()] = ((right - left) // 4, (bottom - top) // 4)
            if texture not in sheets:
                sheets[texture] = (self.check_tga(texture), [])
            dimensions, occupied = sheets[texture]
            self.assertEqual(dimensions, (w, h), key)
            for x, y, r, b in occupied:
                self.assertTrue(left > r or top > b or right < x or bottom < y, key)
            occupied.append((left, top, right, bottom))

        self.assertEqual(len(sizes), 119)
        self.assertEqual(set(sheets), {
            "ClassicAmericaHud.tga", "ClassicChinaHud.tga", "ClassicGLAHud.tga", "ClassicHudDetails.tga"
        })
        for army, code, height, stars in (
            ("america", "sa", 191, (80, 31)), ("china", "sn", 184, (58, 31)), ("gla", "su", 200, (65, 29))
        ):
            self.assertEqual(sizes["ingameui" + army + "base"], (799, height))
            self.assertEqual(sizes[code + "logo"], (139, 109))
            self.assertEqual(sizes[code + "expbar"], (21, 107))
            for end in ("left", "right"):
                self.assertEqual(sizes["classicsplit" + army + end], (48, 224))
            for state in ("", "h", "p", "i"):
                self.assertEqual(sizes[code + "general" + state], stars)
                for button in ("options", "worker", "chat", "beacon"):
                    suffix = "e" if code == "su" and button == "worker" and not state else state
                    self.assertIn(code + button + suffix, sizes)

    def check_tga(self, texture):
        data = (DATA / "Art" / "Textures" / texture).read_bytes()
        # The renderer expects true-colour RLE, with the first scanline at the top.
        self.assertEqual(data[:3], b"\0\0\x0a")
        width, height, bits, descriptor = struct.unpack_from("<HHBB", data, 12)
        self.assertEqual((bits, descriptor), (32, 0x28))
        self.assertLessEqual(max(width, height), 4096)
        pos = 18
        for row in range(height):
            x = 0
            while x < width:
                header = data[pos]
                count = 1 + (header & 127)
                pos += 1 + (4 if header & 128 else count * 4)
                x += count
            self.assertEqual(x, width, (texture, row))
        self.assertEqual(pos, len(data), texture)
        return width, height


if __name__ == "__main__":
    unittest.main()
