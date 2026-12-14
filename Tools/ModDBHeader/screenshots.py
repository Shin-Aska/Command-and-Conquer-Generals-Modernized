"""Export the engine's 24-bit, bottom-up BMPs with just the Python standard library."""

from datetime import datetime
import struct
import zlib


def write_png(path, width, height, rows):
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(data, zlib.crc32(kind))))

    with path.open("xb") as stream:
        stream.write(b"\x89PNG\r\n\x1a\n")
        stream.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))
        stream.write(chunk(b"IDAT", zlib.compress(rows, 4)))
        stream.write(chunk(b"IEND", b""))


def png_rows(bitmap):
    # W3DDisplay::CreateBMPFile writes the same header and padded rows on both OSes.
    if len(bitmap) < 54:
        return None
    magic, size, offset, info, width, height, planes, bits, compression = struct.unpack_from(
        "<2sI4xIIiiHHI", bitmap)
    stride = (width * 3 + 3) & ~3
    if ((magic, offset, info, planes, bits, compression) != (b"BM", 54, 40, 1, 24, 0)
            or width < 4 or height < width // 4 or size != offset + stride * height):
        raise ValueError("Unexpected game screenshot format")
    if len(bitmap) < size:
        return None  # The game is still writing this frame.
    # Leave a zero filter byte before each top-down RGB scanline.
    row_size = width * 3 + 1
    rows = bytearray(row_size * height)
    for y in range(height):
        start = offset + (height - 1 - y) * stride
        bgr = bitmap[start:start + width * 3]
        end = (y + 1) * row_size
        rows[y * row_size + 1:end:3] = bgr[2::3]
        rows[y * row_size + 2:end:3] = bgr[1::3]
        rows[y * row_size + 3:end:3] = bgr[0::3]
    return width, height, rows


def export(profile, shots, final=False):
    count = 0
    for path in sorted(profile.glob("sshot*.bmp")):
        try:
            bitmap = path.read_bytes()
        except PermissionError:
            if final:
                raise
            continue  # The Windows writer may still have the file open.
        frame = png_rows(bitmap)
        if frame is None:
            if final:
                raise ValueError(f"Incomplete screenshot {path}")
            continue
        width, height, rows = frame
        stamp = datetime.fromtimestamp(path.stat().st_mtime).strftime("%Y%m%d-%H%M%S-%f")[:-3]
        name = f"GeneralsModernized-{stamp}"
        # Reserve a unique name even for simultaneous sessions or coarse file timestamps.
        index = 0
        while True:
            prefix = name if index == 0 else f"{name}-{index}"
            try:
                with (shots / f"{prefix}-raw.bmp").open("xb") as raw:
                    raw.write(bitmap)
                break
            except FileExistsError:
                index += 1
        write_png(shots / f"{prefix}-full.png", width, height, rows)
        # A little extra room above centre keeps the carrier mast in the 4:1 crop.
        crop = width // 4
        top = max(0, (height - crop) // 2 - width // 64)
        stride = width * 3 + 1
        header = shots / f"{prefix}-header.png"
        write_png(header, width, crop, rows[top * stride:(top + crop) * stride])
        path.unlink()
        print(header, flush=True)
        count += 1
    return count
