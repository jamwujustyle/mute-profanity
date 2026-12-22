#!/usr/bin/python3
"""Write assets/mute.ico, the Windows icon, from assets/mute-profanity.svg.

The .ico is kept in the repository so that building the Windows program
needs only a C compiler. Run this again when the SVG changes. It needs the
system Python with PyGObject (GdkPixbuf renders the SVG) and Pillow.
"""
from pathlib import Path

import gi

gi.require_version("GdkPixbuf", "2.0")
from gi.repository import GdkPixbuf  # noqa: E402
from PIL import Image  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SIZES = (16, 20, 24, 32, 40, 48, 64, 256)


def render(size: int) -> Image.Image:
    pixbuf = GdkPixbuf.Pixbuf.new_from_file_at_size(str(ROOT / "assets" / "mute-profanity.svg"), size, size)
    return Image.frombytes("RGBA", (pixbuf.get_width(), pixbuf.get_height()), pixbuf.get_pixels(), "raw", "RGBA",
                           pixbuf.get_rowstride())


def main() -> None:
    images = [render(size) for size in SIZES]
    target = ROOT / "assets" / "mute.ico"
    images[-1].save(target, format="ICO", append_images=images[:-1], sizes=[(size, size) for size in SIZES])
    print(f"{target.relative_to(ROOT)}: {target.stat().st_size} bytes, sizes {', '.join(map(str, SIZES))}")


if __name__ == "__main__":
    main()
