"""Writes the small test files in this folder (Python standard library only).

The images all show the same 3x2 picture (rows top to bottom), so the tests
can check that every decoder delivers the same pixels. A width of 3 makes the
BMP rows need padding. image.jpg is written by the small baseline encoder
here (quality 100: every quantization step 1; no chroma subsampling), so it
decodes to the picture within a few levels.

The TIFFs (tiff/) show the picture in the ways TIFF can store it: byte
orders, compressions (none, PackBits, LZW, Deflate), the predictor, strips
and tiles, planar samples, palette, gray at 1 and 16 bits, and alpha;
tiff/gradient.tif is big enough (64x64) for the LZW codes to grow past 9
bits. tiff/gdiplus.tif comes from another encoder, Windows' GDI+ (LZW): it is
image.png saved by System.Drawing (PowerShell: [System.Drawing.Image]::
FromFile(...).Save(..., [System.Drawing.Imaging.ImageFormat]::Tiff)), so the
decoder isn't only checked against the encoder here. Only tiffs() writes
them: python -c "import make_fixtures; make_fixtures.tiffs()".

The sounds (audio/): sine.wav is written here; beat.mp3 (its first second)
and click.ogg come from the Adventure's demo game
(Adventure/AdvEngine/test/data). The audio tests encode Ogg Vorbis
themselves.

The glTF models (gltf/) are written by the small glTF writer here: parts
(meshes with every index size, primitive mode and attribute kind the reader
handles, two materials and a node hierarchy) as .gltf with external files,
as .gltf with data URIs and as .glb; one-quad models for the drawing tests;
and files with errors. Only gltf_models() writes them:
python -c "import make_fixtures; make_fixtures.gltf_models()".

The FBX models (fbx/) are written by the small binary FBX writer here: a
quad, a scene with a cube, two materials, textures and nodes with FBX's
pivots and rotations, files with other axes, the layers' mappings, what the
reader leaves out, and files with errors. Only fbx_models() writes them:
python -c "import make_fixtures; make_fixtures.fbx_models()".

The Unreal packages (unreal/) are written by the small package writer here
(UPackage): an object with every kind of property, the same at an older file
version, a texture with compressed bulk data, properties that can't be read,
files the reader refuses, a project in a zip, and a project for the
importer (unreal_import/: textures, materials and meshes; see
ue_import_project). Only unreal_packages() writes them:
python -c "import make_fixtures; make_fixtures.unreal_packages()".

The video (video/mpeg1.mpg) is made with ffmpeg, if it is on the PATH (it is
skipped otherwise): two seconds of MPEG-1 at 25 pictures per second, 160x120
(not a multiple of 16 high), with the quadrants red, green, blue and white
(left to right, top to bottom), and a 440 Hz sine in MP2 at 44.1 kHz. The
video tests encode Theora themselves.

Run it from anywhere: python make_fixtures.py
"""

import io
import math
import os
import shutil
import struct
import subprocess
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))

# the picture, rows top to bottom
PIXELS = [
    [(255, 0, 0), (0, 255, 0), (0, 0, 255)],
    [(255, 255, 255), (0, 0, 0), (128, 64, 32)],
]
WIDTH = len(PIXELS[0])
HEIGHT = len(PIXELS)


def write(name, data):
    with open(os.path.join(HERE, name), "wb") as f:
        f.write(data)


def bmp():
    """24-bit, uncompressed, rows bottom to top, padded to 4 bytes."""
    stride = (WIDTH * 3 + 3) // 4 * 4
    rows = b""
    for row in reversed(PIXELS):
        line = b"".join(bytes((b, g, r)) for r, g, b in row)
        rows += line + b"\0" * (stride - len(line))
    header_size = 14 + 40
    file_header = struct.pack("<2sIHHI", b"BM", header_size + len(rows), 0, 0, header_size)
    info_header = struct.pack("<IiiHHIIiiII", 40, WIDTH, HEIGHT, 1, 24, 0, len(rows), 2835, 2835, 0, 0)
    return file_header + info_header + rows


def png_chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def png(pixels, color_type):
    """8 bits per channel, colour type 2 (RGB) or 6 (RGBA), no filtering."""
    height = len(pixels)
    width = len(pixels[0])
    raw = b"".join(b"\0" + b"".join(bytes(p) for p in row) for row in pixels)
    return (b"\x89PNG\r\n\x1a\n"
            + png_chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0))
            + png_chunk(b"IDAT", zlib.compress(raw))
            + png_chunk(b"IEND", b""))


def gif():
    """GIF89a with an 8-colour global palette. The LZW data sends a clear code
    before every four pixels, so the code size stays at 4 bits and no real
    compression is needed."""
    palette = []
    for row in PIXELS:
        for p in row:
            if p not in palette:
                palette.append(p)
    palette += [(0, 0, 0)] * (8 - len(palette))
    indices = [palette.index(p) for row in PIXELS for p in row]

    min_code_size = 3
    clear = 1 << min_code_size
    end = clear + 1
    codes = []
    for i, index in enumerate(indices):
        if i % 4 == 0:
            codes.append(clear)
        codes.append(index)
    codes.append(end)
    bits = 0
    nbits = 0
    data = bytearray()
    for code in codes:
        bits |= code << nbits
        nbits += 4
        while nbits >= 8:
            data.append(bits & 0xFF)
            bits >>= 8
            nbits -= 8
    if nbits:
        data.append(bits & 0xFF)

    out = b"GIF89a"
    # screen descriptor: global colour table with 2^(2+1) entries
    out += struct.pack("<HHBBB", WIDTH, HEIGHT, 0x80 | 0x70 | 0x02, 0, 0)
    out += b"".join(bytes(p) for p in palette)
    # image descriptor, no local colour table, not interlaced
    out += b"," + struct.pack("<HHHHB", 0, 0, WIDTH, HEIGHT, 0)
    out += bytes((min_code_size, len(data))) + bytes(data) + b"\0"
    out += b";"
    return out


# the zigzag order of an 8x8 block's coefficients
ZIGZAG = sorted(range(64), key=lambda i: (i // 8 + i % 8, (i // 8) if (i // 8 + i % 8) % 2 else (i % 8)))


def huffman_codes(bits, values):
    """The canonical codes of a JPEG Huffman table: {value: (code, length)}."""
    codes = {}
    code = 0
    k = 0
    for length in range(1, 17):
        for _ in range(bits[length - 1]):
            codes[values[k]] = (code, length)
            code += 1
            k += 1
        code <<= 1
    return codes


def jpeg(pixels):
    """A baseline JFIF: 3 components at 1x1 sampling, all quantization steps 1.

    One DC and one AC table for all components, with the code lengths of the
    standard luminance tables (JPEG Annex K.3); the AC table lists every
    run/size symbol a block of this quality can need.
    """
    width, height = len(pixels[0]), len(pixels)
    dc_bits = [0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0]
    dc_values = list(range(12))
    ac_bits = [0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 125]
    ac_values = [0x00, 0xF0] + [(run << 4) | size for size in range(1, 11) for run in range(16)]
    dc_codes = huffman_codes(dc_bits, dc_values)
    ac_codes = huffman_codes(ac_bits, ac_values)

    out = bytearray()
    acc = [0, 0]  # bit buffer, bit count

    def put(code, length):
        acc[0] = (acc[0] << length) | code
        acc[1] += length
        while acc[1] >= 8:
            acc[1] -= 8
            byte = (acc[0] >> acc[1]) & 0xFF
            out.append(byte)
            if byte == 0xFF:
                out.append(0)  # byte stuffing
        acc[0] &= (1 << acc[1]) - 1

    def put_value(v):
        size = abs(v).bit_length()
        bits = v if v >= 0 else v + (1 << size) - 1
        return size, bits

    def ycc(r, g, b):
        return (0.299 * r + 0.587 * g + 0.114 * b,
                -0.168736 * r - 0.331264 * g + 0.5 * b + 128,
                0.5 * r - 0.418688 * g - 0.081312 * b + 128)

    cos = [[math.cos((2 * x + 1) * u * math.pi / 16) for x in range(8)] for u in range(8)]
    previous_dc = [0, 0, 0]
    for by in range(0, height, 8):
        for bx in range(0, width, 8):
            for c in range(3):
                # the block, edge pixels repeated past the picture, shifted to -128..127
                block = [[ycc(*pixels[min(by + y, height - 1)][min(bx + x, width - 1)])[c] - 128
                          for x in range(8)] for y in range(8)]
                coefficients = [0] * 64
                for v in range(8):
                    for u in range(8):
                        total = sum(block[y][x] * cos[u][x] * cos[v][y] for y in range(8) for x in range(8))
                        cu = 1 / math.sqrt(2) if u == 0 else 1
                        cv = 1 / math.sqrt(2) if v == 0 else 1
                        coefficients[v * 8 + u] = int(round(0.25 * cu * cv * total))
                zz = [coefficients[i] for i in ZIGZAG]
                size, bits = put_value(zz[0] - previous_dc[c])
                previous_dc[c] = zz[0]
                put(*dc_codes[size])
                if size:
                    put(bits, size)
                run = 0
                for v in zz[1:]:
                    if v == 0:
                        run += 1
                        continue
                    while run > 15:
                        put(*ac_codes[0xF0])
                        run -= 16
                    size, bits = put_value(v)
                    put(*ac_codes[(run << 4) | size])
                    put(bits, size)
                    run = 0
                if run:
                    put(*ac_codes[0x00])
    if acc[1]:
        put((1 << (8 - acc[1])) - 1, 8 - acc[1])  # pad with ones

    def segment(marker, data):
        return struct.pack(">BBH", 0xFF, marker, len(data) + 2) + data

    def dht(kind_id, bits, values):
        return bytes([kind_id]) + bytes(bits) + bytes(values)

    return (b"\xFF\xD8"
            + segment(0xE0, b"JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00")
            + segment(0xDB, b"\x00" + bytes([1] * 64))
            + segment(0xC0, struct.pack(">BHHB", 8, height, width, 3)
                      + b"\x01\x11\x00\x02\x11\x00\x03\x11\x00")
            + segment(0xC4, dht(0x00, dc_bits, dc_values) + dht(0x10, ac_bits, ac_values))
            + segment(0xDA, b"\x03\x01\x00\x02\x00\x03\x00\x00\x3F\x00")
            + bytes(out) + b"\xFF\xD9")


def zip_archive():
    path = os.path.join(HERE, "archive.zip")
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("hello.txt", "Hello from the zip\n" * 20, compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("dir/stored.bin", bytes(range(16)), compress_type=zipfile.ZIP_STORED)


# the atlas page atlas/page.png, 8x4: 2x2 blocks, rows top to bottom
ATLAS_BLOCKS = [
    [(255, 0, 0), (0, 255, 0), (0, 0, 255), (0, 0, 128)],
    [(0, 0, 64), (0, 0, 192), (255, 255, 255), (255, 255, 255)],
]

# the frames on it: name, block column and row; green is trimmed out of a 4x4
# image, the blue ones are an animation listed out of order
ATLAS_FRAMES = [
    ("red.png", 0, 0, None),
    ("green.png", 1, 0, (1, 2, 4, 4)),
    ("blue_1.png", 2, 0, None),
    ("blue_10.png", 3, 0, None),
    ("blue_0.png", 0, 1, None),
    ("blue_2.png", 1, 1, None),
]


def atlas_page():
    rows = []
    for block_row in ATLAS_BLOCKS:
        line = [tuple(c) + (255,) for c in block_row for _ in range(2)]
        rows += [line, line]
    return png(rows, 6)


def atlas_frame(name, col, row, trim, scale):
    frame = {"frame": {"x": col * 2, "y": row * 2, "w": 2, "h": 2}, "rotated": False}
    if trim:
        x, y, w, h = trim
        frame["trimmed"] = True
        frame["spriteSourceSize"] = {"x": x, "y": y, "w": 2, "h": 2}
        frame["sourceSize"] = {"w": w, "h": h}
        frame["pivot"] = {"x": 0.25, "y": 1}
    return frame


def atlases():
    """The same frames as TexturePacker's JSON (Hash), JSON (Array) and
    Phaser 3 (two pages, at scale 2) formats."""
    import json
    os.makedirs(os.path.join(HERE, "atlas"), exist_ok=True)
    write("atlas/page.png", atlas_page())
    meta = {"image": "page.png", "size": {"w": 8, "h": 4}, "scale": "1"}
    frames = {name: atlas_frame(name, c, r, t, 1) for name, c, r, t in ATLAS_FRAMES}
    write("atlas/hash.json", json.dumps({"frames": frames, "meta": meta}, indent=1).encode())
    array = [dict(filename=name, **atlas_frame(name, c, r, t, 1)) for name, c, r, t in ATLAS_FRAMES]
    write("atlas/array.json", json.dumps({"frames": array, "meta": meta}, indent=1).encode())
    pages = [
        {"image": "page.png", "format": "RGBA8888", "size": {"w": 8, "h": 4}, "scale": "2", "frames": array[:3]},
        {"image": "page.png", "format": "RGBA8888", "size": {"w": 8, "h": 4}, "scale": 2, "frames": array[3:]},
    ]
    write("atlas/pages.json", json.dumps({"textures": pages}, indent=1).encode())


DEMO_DATA = os.path.join(HERE, "..", "..", "Adventure", "AdvEngine", "test", "data")


def sine_wav(rate=44100, seconds=0.5, freq=440.0, amplitude=0.5):
    """16-bit mono PCM."""
    frames = int(rate * seconds)
    samples = b"".join(struct.pack("<h", int(round(amplitude * 32767 * math.sin(2 * math.pi * freq * i / rate))))
                       for i in range(frames))
    fmt = struct.pack("<HHIIHH", 1, 1, rate, rate * 2, 2, 16)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(samples)) + samples
    return b"RIFF" + struct.pack("<I", len(body)) + body


def mp3_start(data, seconds):
    """The whole MPEG-1 Layer III frames of the first seconds."""
    rates = [44100, 48000, 32000]
    bitrates = [0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320]
    pos = 0
    if data[:3] == b"ID3":
        pos = 10 + ((data[6] << 21) | (data[7] << 14) | (data[8] << 7) | data[9])
    start = pos
    duration = 0.0
    while duration < seconds and pos + 4 <= len(data):
        header = data[pos:pos + 4]
        if header[0] != 0xFF or (header[1] & 0xFE) != 0xFA:
            raise ValueError("not an MPEG-1 Layer III frame at %d" % pos)
        rate = rates[(header[2] >> 2) & 3]
        length = 144 * bitrates[header[2] >> 4] * 1000 // rate + ((header[2] >> 1) & 1)
        pos += length
        duration += 1152 / rate
    return data[start:pos]


def sounds():
    os.makedirs(os.path.join(HERE, "audio"), exist_ok=True)
    write("audio/sine.wav", sine_wav())
    with zipfile.ZipFile(os.path.join(DEMO_DATA, "music.dat")) as z:
        write("audio/beat.mp3", mp3_start(z.read("crazybeat.mp3"), 1.0))
    with zipfile.ZipFile(os.path.join(DEMO_DATA, "sfx.dat")) as z:
        write("audio/click.ogg", z.read("click.ogg"))


def videos():
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        print("ffmpeg not found: video/mpeg1.mpg is kept as it is")
        return
    os.makedirs(os.path.join(HERE, "video"), exist_ok=True)
    quadrant = "s=80x60:r=25:d=2"
    graph = (f"color=c=red:{quadrant}[a];color=c=lime:{quadrant}[b];"
             f"color=c=blue:{quadrant}[c];color=c=white:{quadrant}[d];"
             "[a][b][c][d]xstack=inputs=4:layout=0_0|w0_0|0_h0|w0_h0[v];"
             # ffmpeg's sine has an amplitude of 1/8
             "sine=frequency=440:sample_rate=44100:duration=2,volume=4[s]")
    subprocess.run([ffmpeg, "-y", "-loglevel", "error", "-filter_complex", graph,
                    "-map", "[v]", "-map", "[s]", "-c:v", "mpeg1video", "-q:v", "2",
                    "-c:a", "mp2", "-b:a", "128k", "-f", "mpeg",
                    os.path.join(HERE, "video", "mpeg1.mpg")], check=True)
    print("video/mpeg1.mpg")


def tiff_lzw(data):
    """TIFF's LZW: 9 to 12 bit codes, most significant bit first, starting with
    a clear code; the width grows when the next code would need it, which the
    decoder sees one code early (TIFF's "early change")."""
    out = bytearray()
    acc = 0
    nbits = 0

    def put(code, width):
        nonlocal acc, nbits
        acc = (acc << width) | code
        nbits += width
        while nbits >= 8:
            nbits -= 8
            out.append((acc >> nbits) & 0xFF)

    table = {bytes([i]): i for i in range(256)}
    next_code = 258
    width = 9
    put(256, width)
    word = b""
    for value in data:
        longer = word + bytes([value])
        if longer in table:
            word = longer
            continue
        put(table[word], width)
        table[longer] = next_code
        next_code += 1
        if next_code >= (1 << width) and width < 12:
            width += 1
        if next_code >= 4094:
            put(256, width)
            table = {bytes([i]): i for i in range(256)}
            next_code = 258
            width = 9
        word = bytes([value])
    if word:
        put(table[word], width)
        next_code += 1
        if next_code >= (1 << width) and width < 12:
            width += 1
    put(257, width)
    if nbits:
        out.append((acc << (8 - nbits)) & 0xFF)
    return bytes(out)


def packbits(data):
    """Literal runs only, at most 128 bytes each (a valid PackBits stream)."""
    out = bytearray()
    for i in range(0, len(data), 128):
        chunk = data[i:i + 128]
        out.append(len(chunk) - 1)
        out += chunk
    return bytes(out)


def tiff(samples, width, height, spp, bps=8, big_endian=False, compression=1, predictor=1,
         photometric=2, planar=1, rows_per_strip=None, tile=None, extra=None, color_map=None):
    """A TIFF of one image. 'samples' are the sample values row by row,
    pixel by pixel (all samples of a pixel together), whatever the layout
    in the file is."""
    e = ">" if big_endian else "<"

    def pack_row(values):
        if bps == 16:
            return b"".join(struct.pack(e + "H", v) for v in values)
        if bps == 8:
            return bytes(values)
        bits = "".join(format(v, "0%db" % bps) for v in values)
        bits += "0" * (-len(bits) % 8)
        return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))

    def predict(values, step):
        mask = (1 << bps) - 1
        return [values[i] if i < step else (values[i] - values[i - step]) & mask for i in range(len(values))]

    planes = spp if planar == 2 else 1
    per_chunk = 1 if planar == 2 else spp
    if tile:
        cw, ch = tile
    else:
        cw, ch = width, rows_per_strip or height
    across = (width + cw - 1) // cw
    down = (height + ch - 1) // ch
    chunks = []
    for plane in range(planes):
        for cy in range(down):
            for cx in range(across):
                rows = ch if tile else min(ch, height - cy * ch)
                data = b""
                for r in range(rows):
                    y = cy * ch + r
                    values = []
                    for c in range(cw):
                        x = cx * cw + c
                        for s in range(per_chunk):
                            sample = plane + s
                            inside = x < width and y < height
                            values.append(samples[(y * width + x) * spp + sample] if inside else 0)
                    if predictor == 2:
                        values = predict(values, per_chunk)
                    data += pack_row(values)
                if compression == 5:
                    data = tiff_lzw(data)
                elif compression in (8, 32946):
                    data = zlib.compress(data)
                elif compression == 32773:
                    data = packbits(data)
                chunks.append(data)

    entries = []

    def tag(number, kind, values):
        entries.append((number, kind, values))

    tag(256, 4, [width])
    tag(257, 4, [height])
    tag(258, 3, [bps] * spp)
    tag(259, 3, [compression])
    tag(262, 3, [photometric])
    tag(277, 3, [spp])
    tag(284, 3, [planar])
    if predictor != 1:
        tag(317, 3, [predictor])
    if color_map:
        tag(320, 3, color_map)
    if extra:
        tag(338, 3, extra)
    if tile:
        tag(322, 3, [cw])
        tag(323, 3, [ch])
        offsets_tag, counts_tag = 324, 325
    else:
        tag(278, 4, [ch])
        offsets_tag, counts_tag = 273, 279
    # the image data follows the header; the directory follows the data
    data_start = 8
    offsets = []
    pos = data_start
    for chunk in chunks:
        offsets.append(pos)
        pos += len(chunk) + (len(chunk) & 1)
    tag(offsets_tag, 4, offsets)
    tag(counts_tag, 4, [len(c) for c in chunks])
    entries.sort()
    ifd = pos
    extra_start = ifd + 2 + 12 * len(entries) + 4
    directory = struct.pack(e + "H", len(entries))
    extra_data = b""
    for number, kind, values in entries:
        size = 2 if kind == 3 else 4
        raw = b"".join(struct.pack(e + ("H" if kind == 3 else "I"), v) for v in values)
        if len(raw) <= 4:
            field = raw + b"\0" * (4 - len(raw))
        else:
            field = struct.pack(e + "I", extra_start + len(extra_data))
            extra_data += raw + b"\0" * (len(raw) & 1)
        directory += struct.pack(e + "HHI", number, kind, len(values)) + field
    directory += struct.pack(e + "I", 0)
    header = (b"MM" if big_endian else b"II") + struct.pack(e + "HI", 42, ifd)
    body = b"".join(c + b"\0" * (len(c) & 1) for c in chunks)
    return header + body + directory + extra_data


def tiffs():
    os.makedirs(os.path.join(HERE, "tiff"), exist_ok=True)
    rgb = [v for row in PIXELS for p in row for v in p]
    rgba = [v for row in PIXELS for p in row for v in p + (255,)]
    write("tiff/rgb.tif", tiff(rgb, WIDTH, HEIGHT, 3))
    write("tiff/rgb_be_lzw_predictor.tif", tiff(rgb, WIDTH, HEIGHT, 3, big_endian=True, compression=5,
                                                predictor=2, rows_per_strip=1))
    write("tiff/rgba_deflate_predictor.tif", tiff(rgba, WIDTH, HEIGHT, 4, compression=8, predictor=2, extra=[2]))
    write("tiff/rgb_packbits_planar.tif", tiff(rgb, WIDTH, HEIGHT, 3, compression=32773, planar=2))
    write("tiff/rgb_tiled.tif", tiff(rgb, WIDTH, HEIGHT, 3, compression=32946, tile=(16, 16)))
    # a 4-bit palette with the picture's six colors at 0..5
    colors = [p for row in PIXELS for p in row]
    color_map = ([c[0] * 257 for c in colors] + [0] * 10 + [c[1] * 257 for c in colors] + [0] * 10
                 + [c[2] * 257 for c in colors] + [0] * 10)
    write("tiff/palette4.tif", tiff(list(range(6)), WIDTH, HEIGHT, 1, bps=4, photometric=3, color_map=color_map))
    # gray: 16 bits, big-endian, with the predictor; and 1 bit with 0 as white
    write("tiff/gray16.tif", tiff([0x0000, 0x8080, 0xFFFF, 0x1234, 0xFEDC, 0x4000], WIDTH, HEIGHT, 1, bps=16,
                                  big_endian=True, photometric=1, compression=8, predictor=2))
    write("tiff/bilevel.tif", tiff([1, 0, 1, 0, 1, 0], WIDTH, HEIGHT, 1, bps=1, photometric=0, compression=32773))
    # premultiplied: half transparent red is stored as (128, 0, 0, 128)
    write("tiff/premultiplied.tif", tiff([128, 0, 0, 128, 0, 0, 0, 0], 2, 1, 4, extra=[1]))
    # long enough runs and enough different strings for 10 and 11 bit LZW codes
    gradient = [((x // 3) * 7 + y * 13 + (x * y) % 5) & 0xFF for y in range(64) for x in range(64)]
    write("tiff/gradient.tif", tiff(gradient, 64, 64, 1, photometric=1, compression=5))


# glTF 2.0 models (gltf/), for the ModelFile tests (test_modelfile.cpp) and
# the drawing tests (test_drawing.cpp)

GL_BYTE, GL_UNSIGNED_BYTE, GL_SHORT, GL_UNSIGNED_SHORT, GL_UNSIGNED_INT, GL_FLOAT = 5120, 5121, 5122, 5123, 5125, 5126
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963


class Gltf:
    """A glTF document with one binary buffer and PNG images. It is written
    as .gltf with an external .bin and image files, as .gltf with data URIs,
    or as .glb with the images in the binary chunk."""

    def __init__(self):
        self.doc = {"asset": {"version": "2.0", "generator": "make_fixtures.py"}}
        self.bin = bytearray()
        self.images = []  # (file name, PNG bytes)

    def add(self, key, item):
        self.doc.setdefault(key, []).append(item)
        return len(self.doc[key]) - 1

    def view(self, data, target=None):
        while len(self.bin) % 4:
            self.bin.append(0)
        view = {"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(data)}
        if target:
            view["target"] = target
        self.bin += data
        return self.add("bufferViews", view)

    def accessor(self, values, kind, component, normalized=False, indices=False):
        """values: tuples, or numbers for SCALAR."""
        fmt = {GL_BYTE: "b", GL_UNSIGNED_BYTE: "B", GL_SHORT: "h", GL_UNSIGNED_SHORT: "H",
               GL_UNSIGNED_INT: "I", GL_FLOAT: "f"}[component]
        rows = [v if isinstance(v, tuple) else (v,) for v in values]
        flat = [x for row in rows for x in row]
        data = struct.pack("<%d%s" % (len(flat), fmt), *flat)
        accessor = {"bufferView": self.view(data, ELEMENT_ARRAY_BUFFER if indices else ARRAY_BUFFER),
                    "componentType": component, "count": len(rows), "type": kind}
        if normalized:
            accessor["normalized"] = True
        if kind == "VEC3" and component == GL_FLOAT and not indices:
            # POSITION needs its bounds
            accessor["min"] = [min(r[i] for r in rows) for i in range(3)]
            accessor["max"] = [max(r[i] for r in rows) for i in range(3)]
        return self.add("accessors", accessor)

    def image(self, name, data):
        self.images.append((name, data))
        index = self.add("images", {"name": name})
        return self.add("textures", {"source": index})

    def write(self, path, variant):
        """variant: "gltf" (external files), "embedded" (data URIs) or "glb"."""
        import base64
        import copy
        import json
        doc = copy.deepcopy(self.doc)
        data = bytearray(self.bin)
        folder = os.path.dirname(path)
        base = os.path.splitext(os.path.basename(path))[0]
        for i, (name, png_data) in enumerate(self.images):
            image = doc["images"][i]
            if variant == "gltf":
                image["uri"] = name
                write(os.path.join(folder, name), png_data)
            elif variant == "embedded":
                image["uri"] = "data:image/png;base64," + base64.b64encode(png_data).decode()
            else:
                while len(data) % 4:
                    data.append(0)
                doc.setdefault("bufferViews", []).append({"buffer": 0, "byteOffset": len(data), "byteLength": len(png_data)})
                data += png_data
                image["bufferView"] = len(doc["bufferViews"]) - 1
                image["mimeType"] = "image/png"
        if data:
            buffer = {"byteLength": len(data)}
            if variant == "gltf":
                buffer["uri"] = base + ".bin"
                write(os.path.join(folder, base + ".bin"), bytes(data))
            elif variant == "embedded":
                buffer["uri"] = "data:application/octet-stream;base64," + base64.b64encode(bytes(data)).decode()
            doc["buffers"] = [buffer]
        text = json.dumps(doc, indent=1).encode()
        if variant != "glb":
            write(path, text)
            return
        while len(text) % 4:
            text += b" "
        while len(data) % 4:
            data.append(0)
        chunks = struct.pack("<I4s", len(text), b"JSON") + text
        if data:
            chunks += struct.pack("<I4s", len(data), b"BIN\0") + bytes(data)
        write(path, struct.pack("<4sII", b"glTF", 2, 12 + len(chunks)) + chunks)


def quad_positions(x0, y0, x1, y1):
    """A quad in the xy plane, counter-clockwise seen from +z."""
    return [(x0, y0, 0.0), (x1, y0, 0.0), (x1, y1, 0.0), (x0, y1, 0.0)]


def parts_model():
    """Meshes with the attributes, index sizes, primitive modes and
    materials the reader handles, and a node hierarchy with every kind of
    transformation. test_modelfile.cpp checks what it reads against this."""
    g = Gltf()
    picture = g.image("picture.png", png(PIXELS, 2))
    g.add("materials", {
        "name": "picture",
        "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.5, 0.5, 1.0], "baseColorTexture": {"index": picture},
                                 "metallicFactor": 0.0, "roughnessFactor": 1.0},
        "alphaMode": "MASK", "alphaCutoff": 0.25, "doubleSided": True})
    g.add("materials", {
        "name": "metal",
        "pbrMetallicRoughness": {"baseColorFactor": [1.0, 0.0, 0.0, 0.5], "metallicFactor": 1.0, "roughnessFactor": 0.5},
        "alphaMode": "BLEND"})
    # mesh 0 "box": a quad with normals, texture coordinates and 16-bit
    # indices, and a quad with vertex colours and 8-bit indices
    top = {
        "attributes": {
            "POSITION": g.accessor(quad_positions(0.0, 0.0, 1.0, 1.0), "VEC3", GL_FLOAT),
            "NORMAL": g.accessor([(0.0, 0.0, 1.0)] * 4, "VEC3", GL_FLOAT),
            "TEXCOORD_0": g.accessor([(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)], "VEC2", GL_FLOAT),
        },
        "indices": g.accessor([0, 1, 2, 0, 2, 3], "SCALAR", GL_UNSIGNED_SHORT, indices=True),
        "material": 0}
    side = {
        "attributes": {
            "POSITION": g.accessor([(0.0, 0.0, 0.0), (0.0, 0.0, 1.0), (0.0, 1.0, 1.0), (0.0, 1.0, 0.0)], "VEC3", GL_FLOAT),
            "NORMAL": g.accessor([(-1.0, 0.0, 0.0)] * 4, "VEC3", GL_FLOAT),
            "COLOR_0": g.accessor([(255, 0, 0, 255), (0, 255, 0, 255), (0, 0, 255, 255), (255, 255, 255, 51)],
                                  "VEC4", GL_UNSIGNED_BYTE, normalized=True),
        },
        "indices": g.accessor([0, 1, 2, 0, 2, 3], "SCALAR", GL_UNSIGNED_BYTE, indices=True),
        "material": 1}
    g.add("meshes", {"name": "box", "primitives": [top, side]})
    # mesh 1 "strip": a triangle strip with 32-bit indices, quantized texture
    # coordinates, no normals and no material
    g.add("meshes", {"name": "strip", "primitives": [{
        "attributes": {
            "POSITION": g.accessor([(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (1.0, 1.0, 0.0)], "VEC3", GL_FLOAT),
            "TEXCOORD_0": g.accessor([(0, 0), (65535, 0), (0, 65535), (65535, 65535)], "VEC2", GL_UNSIGNED_SHORT,
                                     normalized=True),
        },
        "indices": g.accessor([0, 1, 2, 3], "SCALAR", GL_UNSIGNED_INT, indices=True),
        "mode": 5}]})
    # mesh 2 (no name): a triangle fan without indices
    g.add("meshes", {"primitives": [{
        "attributes": {"POSITION": g.accessor(quad_positions(0.0, 0.0, 1.0, 1.0), "VEC3", GL_FLOAT)},
        "mode": 6}]})
    s = math.sqrt(0.5)
    g.doc["nodes"] = [
        {"name": "body", "mesh": 0, "translation": [1.0, 2.0, 3.0], "children": [1, 2, 3]},
        {"name": "socket_left", "translation": [0.5, 0.0, 0.0], "rotation": [0.0, s, 0.0, s]},
        {"name": "socket_right", "scale": [2.0, 2.0, 2.0], "children": [4]},
        # column-major: a translation by (0, 1, 0)
        {"name": "arm", "mesh": 1, "matrix": [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1]},
        {"name": "tip", "mesh": 2},
        {"name": "marker"},
        # the second user of mesh 0
        {"name": "body_copy", "mesh": 0, "translation": [-1.0, 0.0, 0.0]},
        # not in the scene
        {"name": "unused"},
    ]
    g.doc["scenes"] = [{"nodes": [0, 5, 6]}]
    g.doc["scene"] = 0
    return g


def animated_model():
    """A hierarchy base > arm > hand and a quad with a morph target, with
    animations of every path and interpolation. test_animation.cpp checks
    what it reads against this."""
    g = Gltf()
    g.doc["extensionsUsed"] = ["KHR_mesh_quantization"]
    quad = g.accessor(quad_positions(0.0, 0.0, 1.0, 1.0), "VEC3", GL_FLOAT)
    g.add("meshes", {"name": "quad", "primitives": [{"attributes": {"POSITION": quad}}]})
    g.add("meshes", {"name": "morph", "primitives": [{
        "attributes": {"POSITION": quad},
        "targets": [{"POSITION": g.accessor([(0.0, 0.0, 1.0)] * 4, "VEC3", GL_FLOAT)}]}]})
    g.doc["nodes"] = [
        {"name": "base", "mesh": 0, "children": [1]},
        {"name": "arm", "translation": [1.0, 0.0, 0.0], "children": [2]},
        {"name": "hand"},
        {"name": "morph", "mesh": 1},
    ]
    g.doc["scenes"] = [{"nodes": [0, 3]}]
    g.doc["scene"] = 0
    scalars = lambda values: g.accessor(values, "SCALAR", GL_FLOAT)

    def animation(name, channels):
        samplers = []
        targets = []
        for node, path, interpolation, times, values in channels:
            samplers.append({"input": times, "output": values, "interpolation": interpolation})
            targets.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path}})
        item = {"samplers": samplers, "channels": targets}
        if name:
            item["name"] = name
        g.add("animations", item)

    # "move": the base along x, then up y
    animation("move", [(0, "translation", "LINEAR", scalars([0.0, 1.0, 2.0]),
                        g.accessor([(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 2.0, 0.0)], "VEC3", GL_FLOAT))])
    # "turn": the arm a quarter round y, as normalized shorts
    # (KHR_mesh_quantization), and the hand's scale doubled at 0.5 s (STEP)
    q = round(math.sqrt(0.5) * 32767)
    animation("turn", [
        (1, "rotation", "LINEAR", scalars([0.0, 1.0]), g.accessor([(0, 0, 0, 32767), (0, q, 0, q)], "VEC4", GL_SHORT,
                                                                   normalized=True)),
        (2, "scale", "STEP", scalars([0.0, 0.5]), g.accessor([(1.0, 1.0, 1.0), (2.0, 2.0, 2.0)], "VEC3", GL_FLOAT))])
    # "spline": the hand from x 0 to 2 in 2 s, leaving at 1 unit per second
    # (in-tangent, value, out-tangent per key): 1.25 at 1 s
    animation("spline", [(2, "translation", "CUBICSPLINE", scalars([0.0, 2.0]), g.accessor(
        [(0.0, 0.0, 0.0), (0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 0.0, 0.0), (2.0, 0.0, 0.0), (0.0, 0.0, 0.0)],
        "VEC3", GL_FLOAT))])
    # no name, and only the morph target's weight: left out with a warning
    animation(None, [(3, "weights", "LINEAR", scalars([0.0, 1.0]), scalars([0.0, 1.0]))])
    return g


def skinned_model():
    """A cylinder along y (radius 0.25, 2 high, rings every 0.25) skinned to
    the joints root > middle > top at the heights 0, 1 and 2, with the
    weights blending from one joint to the next. The mesh node stands at x
    5, which the skinned draw ignores. "bend" turns the middle joint a
    quarter round z in 1 s. test_skin.cpp checks what it reads against
    this; the weights of the third ring are stored doubled (normalised when
    read) and the joints as unsigned bytes."""
    g = Gltf()
    sides = 8
    positions, normals, joints, weights = [], [], [], []
    for ring in range(9):
        y = ring * 0.25
        # the weight of the joint below and the one above the vertex
        if y <= 1.0:
            pair, upper = (0, 1), y
        else:
            pair, upper = (1, 2), y - 1.0
        scale = 2.0 if ring == 2 else 1.0
        for side in range(sides):
            a = 2 * math.pi * side / sides
            positions.append((0.25 * math.cos(a), y, 0.25 * math.sin(a)))
            normals.append((math.cos(a), 0.0, math.sin(a)))
            joints.append((pair[0], pair[1], 0, 0))
            weights.append(((1.0 - upper) * scale, upper * scale, 0.0, 0.0))
    indices = []
    for ring in range(8):
        for side in range(sides):
            a = ring * sides + side
            b = ring * sides + (side + 1) % sides
            # counter-clockwise seen from outside
            indices += [a, b + sides, b, a, a + sides, b + sides]
    g.add("materials", {"name": "skin", "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.6, 0.4, 1.0],
                                                                 "metallicFactor": 0.0, "roughnessFactor": 0.6}})
    g.add("meshes", {"name": "cylinder", "primitives": [{
        "attributes": {
            "POSITION": g.accessor(positions, "VEC3", GL_FLOAT),
            "NORMAL": g.accessor(normals, "VEC3", GL_FLOAT),
            "JOINTS_0": g.accessor(joints, "VEC4", GL_UNSIGNED_BYTE),
            "WEIGHTS_0": g.accessor(weights, "VEC4", GL_FLOAT),
        },
        "indices": g.accessor(indices, "SCALAR", GL_UNSIGNED_SHORT, indices=True),
        "material": 0}]})
    # the inverse bind matrices: the joints stand at 0, 1 and 2 (column-major)
    inverse_bind = [(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, -float(h), 0.0, 1.0)
                    for h in range(3)]
    g.add("skins", {"name": "body", "joints": [1, 2, 3], "skeleton": 1,
                    "inverseBindMatrices": g.accessor(inverse_bind, "MAT4", GL_FLOAT)})
    g.doc["nodes"] = [
        {"name": "cylinder", "mesh": 0, "skin": 0, "translation": [5.0, 0.0, 0.0]},
        {"name": "root", "children": [2]},
        {"name": "middle", "translation": [0.0, 1.0, 0.0], "children": [3]},
        {"name": "top", "translation": [0.0, 1.0, 0.0]},
    ]
    g.doc["scenes"] = [{"nodes": [0, 1]}]
    g.doc["scene"] = 0
    s = math.sqrt(0.5)
    g.add("animations", {"name": "bend",
                         "samplers": [{"input": g.accessor([0.0, 1.0], "SCALAR", GL_FLOAT),
                                       "output": g.accessor([(0.0, 0.0, 0.0, 1.0), (0.0, 0.0, s, s)], "VEC4", GL_FLOAT),
                                       "interpolation": "LINEAR"}],
                         "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}]})
    return g


def skinned_quad():
    """For the drawing tests: a white quad from (0, 0) to (1, 2), its lower
    half on the joint "base" (at 0), its top edge on "tip" (at 1)."""
    g = Gltf()
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 1.0, 0.0), (0.0, 1.0, 0.0), (1.0, 2.0, 0.0), (0.0, 2.0, 0.0)]
    g.add("materials", {"pbrMetallicRoughness": {"metallicFactor": 0.0}})
    g.add("meshes", {"primitives": [{
        "attributes": {
            "POSITION": g.accessor(positions, "VEC3", GL_FLOAT),
            "NORMAL": g.accessor([(0.0, 0.0, 1.0)] * 6, "VEC3", GL_FLOAT),
            "TEXCOORD_0": g.accessor([(0.0, 0.0)] * 6, "VEC2", GL_FLOAT),
            "JOINTS_0": g.accessor([(0, 0, 0, 0)] * 4 + [(1, 0, 0, 0)] * 2, "VEC4", GL_UNSIGNED_SHORT),
            "WEIGHTS_0": g.accessor([(255, 0, 0, 0)] * 6, "VEC4", GL_UNSIGNED_BYTE, normalized=True),
        },
        "indices": g.accessor([0, 1, 2, 0, 2, 3, 3, 2, 4, 3, 4, 5], "SCALAR", GL_UNSIGNED_SHORT, indices=True),
        "material": 0}]})
    g.add("skins", {"joints": [1, 2], "inverseBindMatrices": g.accessor(
        [(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, -float(h), 0.0, 1.0) for h in range(2)],
        "MAT4", GL_FLOAT)})
    g.doc["nodes"] = [
        {"name": "quad", "mesh": 0, "skin": 0},
        {"name": "base", "children": [2]},
        {"name": "tip", "translation": [0.0, 1.0, 0.0]},
    ]
    g.doc["scenes"] = [{"nodes": [0, 1]}]
    return g


def skinned_problems():
    """Skins the reader leaves out or changes, each with its warning: 65
    joints (more than the engine's 64), eight influences on a vertex (the
    strongest four are kept), a vertex without weights, and a mesh skinned
    by a skin with fewer joints than its vertices name."""
    g = Gltf()
    triangle = g.accessor([(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)], "VEC3", GL_FLOAT)
    one = [(0, 0, 0, 0)] * 3
    g.add("meshes", {"name": "many", "primitives": [{"attributes": {
        "POSITION": triangle, "JOINTS_0": g.accessor([(64, 0, 0, 0)] * 3, "VEC4", GL_UNSIGNED_BYTE),
        "WEIGHTS_0": g.accessor([(1.0, 0.0, 0.0, 0.0)] * 3, "VEC4", GL_FLOAT)}}]})
    # vertex 0: joints 0..7 with the weights 1..8 (the strongest: 7, 6, 5, 4);
    # vertex 1 has no weights
    g.add("meshes", {"name": "eight", "primitives": [{"attributes": {
        "POSITION": triangle,
        "JOINTS_0": g.accessor([(0, 1, 2, 3)] * 3, "VEC4", GL_UNSIGNED_BYTE),
        "WEIGHTS_0": g.accessor([(1.0, 2.0, 3.0, 4.0), (0.0, 0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0)], "VEC4", GL_FLOAT),
        "JOINTS_1": g.accessor([(4, 5, 6, 7)] * 3, "VEC4", GL_UNSIGNED_BYTE),
        "WEIGHTS_1": g.accessor([(5.0, 6.0, 7.0, 8.0), (0.0, 0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 0.0)], "VEC4", GL_FLOAT)}}]})
    g.add("meshes", {"name": "beyond", "primitives": [{"attributes": {
        "POSITION": triangle, "JOINTS_0": g.accessor([(3, 0, 0, 0)] * 3, "VEC4", GL_UNSIGNED_BYTE),
        "WEIGHTS_0": g.accessor([(1.0, 0.0, 0.0, 0.0)] * 3, "VEC4", GL_FLOAT)}}]})
    g.doc["nodes"] = [{"name": "joint %d" % i} for i in range(65)] + [
        {"name": "many", "mesh": 0, "skin": 0},
        {"name": "eight", "mesh": 1, "skin": 1},
        {"name": "beyond", "mesh": 2, "skin": 2},
    ]
    g.doc["skins"] = [{"name": "big", "joints": list(range(65))}, {"name": "eight", "joints": list(range(8))},
                      {"name": "small", "joints": [0, 1]}]
    g.doc["scenes"] = [{"nodes": list(range(68))}]
    return g


def quad_model(name, x0, y0, x1, y1, material, colors=None, texcoords=True, clockwise=False, normal=(0.0, 0.0, 1.0),
               lightmap=False):
    """A one-quad model for the drawing tests. Clockwise: seen from +z, the
    quad shows its back. Lightmap: lightmap coordinates (TEXCOORD_1) over the
    whole lightmap, as the texture coordinates."""
    g = Gltf()
    positions = quad_positions(x0, y0, x1, y1)
    if clockwise:
        positions = [positions[0], positions[3], positions[2], positions[1]]
    attributes = {
        "POSITION": g.accessor(positions, "VEC3", GL_FLOAT),
        "NORMAL": g.accessor([normal] * 4, "VEC3", GL_FLOAT),
    }
    if texcoords:
        # v from the top of the image
        uv = [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)]
        if clockwise:
            uv = [uv[0], uv[3], uv[2], uv[1]]
        attributes["TEXCOORD_0"] = g.accessor(uv, "VEC2", GL_FLOAT)
        if lightmap:
            attributes["TEXCOORD_1"] = g.accessor(uv, "VEC2", GL_FLOAT)
    if colors:
        attributes["COLOR_0"] = g.accessor(colors, "VEC3", GL_FLOAT)
    # images of the material's textures: (file name, PNG bytes) under
    # "image" (the base colour), "mr_image", "normal_image",
    # "occlusion_image" and "emissive_image"
    material = dict(material)
    pbr = dict(material.get("pbrMetallicRoughness", {}))
    for key, texture in (("image", "baseColorTexture"), ("mr_image", "metallicRoughnessTexture")):
        if key in material:
            image = material.pop(key)
            pbr[texture] = {"index": g.image(image[0], image[1])}
    if pbr:
        material["pbrMetallicRoughness"] = pbr
    for key, texture in (("normal_image", "normalTexture"), ("occlusion_image", "occlusionTexture"),
                         ("emissive_image", "emissiveTexture")):
        if key in material:
            image = material.pop(key)
            info = dict(material.get(texture, {}))
            info["index"] = g.image(image[0], image[1])
            material[texture] = info
    if "extensions" in material:
        g.doc["extensionsUsed"] = sorted(material["extensions"])
    g.add("materials", material)
    g.add("meshes", {"primitives": [{"attributes": attributes,
                                     "indices": g.accessor([0, 1, 2, 0, 2, 3], "SCALAR", GL_UNSIGNED_SHORT, indices=True),
                                     "material": 0}]})
    g.doc["nodes"] = [{"name": name, "mesh": 0}]
    g.doc["scenes"] = [{"nodes": [0]}]
    return g


def gltf_models():
    os.makedirs(os.path.join(HERE, "gltf"), exist_ok=True)
    path = lambda name: os.path.join(HERE, "gltf", name)
    parts = parts_model()
    parts.write(path("parts.gltf"), "gltf")
    parts.write(path("parts_embedded.gltf"), "embedded")
    parts.write(path("parts.glb"), "glb")
    animated_model().write(path("animated.gltf"), "embedded")
    skinned_model().write(path("skinned.gltf"), "embedded")
    skinned_model().write(path("skinned.glb"), "glb")
    skinned_quad().write(path("skinned_quad.gltf"), "embedded")
    skinned_problems().write(path("skinned_problems.gltf"), "embedded")

    # the drawing tests: image.png on a quad of 3x2 pixels; grey vertex
    # colours (linear 0.5, sRGB 188) on a white quad; rgba.png (an opaque red
    # and a clear blue pixel) on a 2x1 quad with an alpha mask; the back of a
    # green double-sided quad, its normals away from the viewer. All have
    # texture coordinates: a lit draw without them makes NVIDIA's driver
    # recompile the vertex shader once, which its debug output reports
    white = {"pbrMetallicRoughness": {"metallicFactor": 0.0}}
    quad_model("picture", 0, 0, 3, 2, dict(white, image=("picture.png", png(PIXELS, 2)))).write(
        path("quad_picture.gltf"), "embedded")
    # the same with picture.png as a file, which parts.gltf names too (shared textures)
    quad_model("picture", 0, 0, 3, 2, dict(white, image=("picture.png", png(PIXELS, 2)))).write(
        path("quad_picture_file.gltf"), "gltf")
    quad_model("grey", 0, 0, 3, 2, white, colors=[(0.5, 0.5, 0.5)] * 4).write(
        path("quad_colors.gltf"), "embedded")
    quad_model("mask", 0, 0, 2, 1, dict(white, alphaMode="MASK", alphaCutoff=0.5,
                                         image=("rgba.png", png([[(255, 0, 0, 255), (0, 0, 255, 0)]], 6)))).write(
        path("quad_mask.gltf"), "embedded")
    green = {"pbrMetallicRoughness": {"baseColorFactor": [0.0, 1.0, 0.0, 1.0], "metallicFactor": 0.0},
             "doubleSided": True}
    quad_model("back", 0, 0, 3, 2, green, clockwise=True, normal=(0.0, 0.0, -1.0)).write(
        path("quad_back.gltf"), "embedded")

    # the metallic-roughness material (BuiltinShader::Pbr): a red rough metal
    # and a red rough dielectric side by side on a 2x1 quad, by the factors
    # and by a metallic-roughness texture; a black quad giving off orange
    # light (linear 0.5, 0.25, 0 with the strength 2); a 3x1 white quad with
    # a normal map: flat, turned 60 degrees towards +x and towards +y (up)
    red_metal = {"pbrMetallicRoughness": {"baseColorFactor": [1.0, 0.0, 0.0, 1.0], "metallicFactor": 1.0,
                                          "roughnessFactor": 1.0}}
    red_dielectric = {"pbrMetallicRoughness": {"baseColorFactor": [1.0, 0.0, 0.0, 1.0], "metallicFactor": 0.0,
                                               "roughnessFactor": 1.0}}
    quad_model("metal", 0, 0, 1, 1, red_metal).write(path("quad_metal.gltf"), "embedded")
    quad_model("dielectric", 1, 0, 2, 1, red_dielectric).write(path("quad_dielectric.gltf"), "embedded")
    quad_model("metal_texture", 0, 0, 2, 1, dict(red_metal, mr_image=(
        "metal_roughness.png", png([[(0, 255, 255), (0, 255, 0)]], 2)))).write(path("quad_metal_texture.gltf"), "embedded")
    quad_model("emissive", 0, 0, 1, 1, {
        "pbrMetallicRoughness": {"baseColorFactor": [0.0, 0.0, 0.0, 1.0], "metallicFactor": 0.0},
        "emissiveFactor": [0.5, 0.25, 0.0],
        "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 2.0}}}).write(
        path("quad_emissive.gltf"), "embedded")
    # a 2x1 white rough dielectric quad with lightmap coordinates (TEXCOORD_1)
    quad_model("lightmapped", 0, 0, 2, 1, dict(white, pbrMetallicRoughness={"metallicFactor": 0.0, "roughnessFactor": 1.0}),
               lightmap=True).write(path("quad_lightmap.gltf"), "embedded")
    normals = [[(128, 128, 255), (238, 128, 191), (128, 238, 191)]]
    quad_model("normals", 0, 0, 3, 1, dict(white, normal_image=("normals.png", png(normals, 2)))).write(
        path("quad_normals.gltf"), "embedded")

    # every part of the metallic-roughness material, for test_modelfile.cpp
    quad_model("pbr", 0, 0, 1, 1, {
        "name": "pbr",
        "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.5, 0.5, 1.0], "metallicFactor": 0.25,
                                 "roughnessFactor": 0.75},
        "mr_image": ("metal_roughness.png", png([[(0, 255, 255), (0, 255, 0)]], 2)),
        "normal_image": ("normals.png", png(normals, 2)), "normalTexture": {"scale": 0.5},
        "occlusion_image": ("occlusion.png", png([[(128, 128, 128)]], 2)), "occlusionTexture": {"strength": 0.8},
        "emissive_image": ("emissive.png", png([[(255, 255, 255)]], 2)), "emissiveFactor": [1.0, 0.5, 0.0],
        "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 2.0}}}).write(
        path("pbr.gltf"), "embedded")

    # files with errors: the reader says why instead of crashing
    write("gltf/broken.gltf", b'{"asset": {"version": "2.0"}, "nodes": [')
    write("gltf/missing_buffer.gltf", json_bytes({
        "asset": {"version": "2.0"}, "buffers": [{"uri": "nothere.bin", "byteLength": 12}]}))
    write("gltf/draco.gltf", json_bytes({
        "asset": {"version": "2.0"}, "extensionsUsed": ["KHR_draco_mesh_compression"],
        "extensionsRequired": ["KHR_draco_mesh_compression"]}))
    with open(path("parts.glb"), "rb") as f:
        write("gltf/truncated.glb", f.read()[:100])
    # an index past the vertices: the file is invalid
    g = Gltf()
    g.add("meshes", {"name": "bad", "primitives": [{
        "attributes": {"POSITION": g.accessor(quad_positions(0.0, 0.0, 1.0, 1.0), "VEC3", GL_FLOAT)},
        "indices": g.accessor([0, 1, 7], "SCALAR", GL_UNSIGNED_SHORT, indices=True)}]})
    g.doc["nodes"] = [{"name": "bad", "mesh": 0}]
    g.write(path("bad_index.gltf"), "embedded")
    # lines next to a triangle: the lines are left out
    g = Gltf()
    positions = g.accessor(quad_positions(0.0, 0.0, 1.0, 1.0), "VEC3", GL_FLOAT)
    g.add("meshes", {"name": "mixed", "primitives": [
        {"attributes": {"POSITION": positions}, "mode": 1},
        {"attributes": {"POSITION": positions},
         "indices": g.accessor([0, 1, 2], "SCALAR", GL_UNSIGNED_SHORT, indices=True)}]})
    g.doc["nodes"] = [{"name": "mixed", "mesh": 0}]
    g.write(path("lines.gltf"), "embedded")
    # images that can't be decoded: not an image, a PNG and a JPEG with
    # broken data; the model is read without their textures
    for name, data in (("garbage", b"this is no image"),
                       ("broken_png", b"\x89PNG\r\n\x1a\n" + b"\0" * 40),
                       ("broken_jpeg", b"\xff\xd8\xff\xe0" + b"\x12" * 40)):
        g = quad_model(name, 0, 0, 1, 1, dict(white, image=(name + ".png", data)))
        g.write(path("bad_image_%s.gltf" % name), "embedded")


# ---- binary FBX (fbx/) ----
#
# A small writer of FBX's record tree: a record is a name, typed properties
# and nested records; arrays are plain or zlib-compressed. Versions from
# 7500 have 64-bit offsets, older ones 32-bit.

def fbx_i(v): return ("I", v)
def fbx_l(v): return ("L", v)
def fbx_d(v): return ("D", v)
def fbx_s(v): return ("S", v)
def fbx_r(v): return ("R", v)
def fbx_array(kind, values, compress): return (kind, list(values), compress)


class FbxRecord:
    def __init__(self, name, props=(), children=()):
        self.name = name
        self.props = list(props)
        self.children = list(children)


def fbx_property(p):
    kind = p[0]
    if kind in "ILDFY":
        fmt = {"I": "<i", "L": "<q", "D": "<d", "F": "<f", "Y": "<h"}[kind]
        return kind.encode() + struct.pack(fmt, p[1])
    if kind in "SR":
        data = p[1].encode() if isinstance(p[1], str) else p[1]
        return kind.encode() + struct.pack("<I", len(data)) + data
    values, compress = p[1], p[2]
    raw = struct.pack("<%d%s" % (len(values), {"d": "d", "f": "f", "i": "i", "l": "q"}[kind]), *values)
    data = zlib.compress(raw) if compress else raw
    return kind.encode() + struct.pack("<III", len(values), 1 if compress else 0, len(data)) + data


def fbx_record(record, offset, wide):
    head = 25 if wide else 13
    name = record.name.encode()
    props = b"".join(fbx_property(p) for p in record.props)
    body = b""
    pos = offset + head + len(name) + len(props)
    for child in record.children:
        data = fbx_record(child, pos, wide)
        body += data
        pos += len(data)
    # a list of nested records ends with an empty record (as does a record without anything)
    if record.children or not record.props:
        body += b"\0" * head
        pos += head
    fmt = "<QQQB" if wide else "<IIIB"
    return struct.pack(fmt, pos, len(record.props), len(props), len(name)) + name + props + body


def fbx_file(version, records):
    wide = version >= 7500
    data = b"Kaydara FBX Binary  \x00\x1a\x00" + struct.pack("<I", version)
    for record in records:
        data += fbx_record(record, len(data), wide)
    return data + b"\0" * (25 if wide else 13) + b"\0" * 16


def fbx_p(name, kind, *values):
    props = [fbx_s(name), fbx_s(kind), fbx_s(""), fbx_s("")]
    for v in values:
        props.append(fbx_d(float(v)) if isinstance(v, float) else fbx_i(v) if isinstance(v, int) else fbx_s(v))
    return FbxRecord("P", props)


def fbx_props70(*ps):
    return FbxRecord("Properties70", [], ps)


def fbx_global(up=1, up_sign=1, front=2, front_sign=1, coord=0, coord_sign=1, unit=1.0):
    return FbxRecord("GlobalSettings", [], [FbxRecord("Version", [fbx_i(1000)]), fbx_props70(
        fbx_p("UpAxis", "int", up), fbx_p("UpAxisSign", "int", up_sign),
        fbx_p("FrontAxis", "int", front), fbx_p("FrontAxisSign", "int", front_sign),
        fbx_p("CoordAxis", "int", coord), fbx_p("CoordAxisSign", "int", coord_sign),
        fbx_p("UnitScaleFactor", "double", unit))])


def fbx_object(kind, oid, name, subclass, children):
    return FbxRecord(kind, [fbx_l(oid), fbx_s(name + "\x00\x01" + kind), fbx_s(subclass)], children)


def fbx_layer(element, mapping, reference, values_name, values, compress, index_name=None, indices=None):
    children = [FbxRecord("Version", [fbx_i(101)]), FbxRecord("Name", [fbx_s("")]),
                FbxRecord("MappingInformationType", [fbx_s(mapping)]),
                FbxRecord("ReferenceInformationType", [fbx_s(reference)]),
                FbxRecord(values_name, [fbx_array("i" if element == "LayerElementMaterial" else "d", values, compress)])]
    if index_name:
        children.append(FbxRecord(index_name, [fbx_array("i", indices, compress)]))
    return FbxRecord(element, [fbx_i(0)], children)


def fbx_geometry(oid, name, points, polygons, layers, compress):
    """points: (x, y, z) each; polygons: lists of point indices (the last one is stored as ~index)"""
    indices = []
    for polygon in polygons:
        indices += polygon[:-1] + [~polygon[-1]]
    return fbx_object("Geometry", oid, name, "Mesh", [
        FbxRecord("Vertices", [fbx_array("d", [c for p in points for c in p], compress)]),
        FbxRecord("PolygonVertexIndex", [fbx_array("i", indices, compress)]),
        FbxRecord("GeometryVersion", [fbx_i(124)])] + layers)


def fbx_model(oid, name, kind="Mesh", *ps):
    return fbx_object("Model", oid, name, kind, [FbxRecord("Version", [fbx_i(232)]), fbx_props70(*ps)])


def fbx_material(oid, name, shading, *ps):
    return fbx_object("Material", oid, name, "", [FbxRecord("Version", [fbx_i(102)]),
                                                 FbxRecord("ShadingModel", [fbx_s(shading)]), fbx_props70(*ps)])


def fbx_texture(oid, name, file_name="", relative=""):
    return fbx_object("Texture", oid, name, "", [FbxRecord("Type", [fbx_s("TextureVideoClip")]),
                                                FbxRecord("FileName", [fbx_s(file_name)]),
                                                FbxRecord("RelativeFilename", [fbx_s(relative)])])


def fbx_video(oid, name, file_name, content=b""):
    return fbx_object("Video", oid, name, "Clip", [FbxRecord("Type", [fbx_s("Clip")]),
                                                  FbxRecord("Filename", [fbx_s(file_name)]),
                                                  FbxRecord("RelativeFilename", [fbx_s(file_name)]),
                                                  FbxRecord("Content", [fbx_r(content)])])


def fbx_connections(*links):
    """links: (child, parent) or (child, parent, property)"""
    records = []
    for link in links:
        if len(link) == 2:
            records.append(FbxRecord("C", [fbx_s("OO"), fbx_l(link[0]), fbx_l(link[1])]))
        else:
            records.append(FbxRecord("C", [fbx_s("OP"), fbx_l(link[0]), fbx_l(link[1]), fbx_s(link[2])]))
    return FbxRecord("Connections", [], records)


def fbx_scene(version, settings, objects, links, definitions=()):
    records = [FbxRecord("FBXHeaderExtension", [], [FbxRecord("FBXVersion", [fbx_i(version)])]), settings]
    if definitions:
        records.append(FbxRecord("Definitions", [], definitions))
    records += [FbxRecord("Objects", [], objects), fbx_connections(*links)]
    return fbx_file(version, records)


def fbx_models():
    """The FBX test files: quad.fbx (version 7400: 32-bit offsets, plain
    arrays); scene.fbx (7700, compressed arrays: a cube with two materials,
    an embedded and a file texture, a material template, nodes with pivots,
    offsets, pre-rotation and rotation orders, a shared and a moved copy of
    the mesh); zup.fbx (z up, metres); mirrored.fbx (a left-handed file);
    mappings.fbx (the layers' mappings, an L-shaped hexagon); problems.fbx
    (what is left out, with warnings); and files with errors."""
    os.makedirs(os.path.join(HERE, "fbx"), exist_ok=True)
    rect = [(0, 0, 0), (200, 0, 0), (200, 100, 0), (0, 100, 0)]

    # a quad 2 m x 1 m, moved 1 m along x, with a red Lambert material at half its colour
    write("fbx/quad.fbx", fbx_scene(7400, fbx_global(), [
        fbx_geometry(10, "", rect, [[0, 1, 2, 3]], [
            fbx_layer("LayerElementNormal", "ByPolygonVertex", "Direct", "Normals", [0, 0, 1] * 4, False),
            fbx_layer("LayerElementUV", "ByPolygonVertex", "IndexToDirect", "UV", [0, 0, 1, 0, 1, 1, 0, 1], False,
                      "UVIndex", [0, 1, 2, 3]),
            fbx_layer("LayerElementMaterial", "AllSame", "IndexToDirect", "Materials", [0], False)], False),
        fbx_model(20, "quad", "Mesh", fbx_p("Lcl Translation", "Lcl Translation", 100.0, 0.0, 0.0)),
        fbx_material(30, "red", "lambert", fbx_p("DiffuseColor", "Color", 1.0, 0.0, 0.0),
                     fbx_p("DiffuseFactor", "Number", 0.5))],
        [(20, 0), (10, 20), (30, 20)]))

    # a cube of 1 m from the origin: corner i is at (x, y, z) = bits 0, 1, 2 of i
    cube = [((i & 1) * 100, (i >> 1 & 1) * 100, (i >> 2 & 1) * 100) for i in range(8)]
    faces = [[0, 2, 3, 1], [4, 5, 7, 6], [0, 4, 6, 2], [1, 3, 7, 5], [0, 1, 5, 4], [2, 6, 7, 3]]
    face_normals = [0, 0, -1, 0, 0, 1, -1, 0, 0, 1, 0, 0, 0, -1, 0, 0, 1, 0]
    colors = [1, 0, 0, 1] + [1, 1, 1, 1] * 7
    box_layers = [
        fbx_layer("LayerElementNormal", "ByPolygon", "Direct", "Normals", face_normals, True),
        fbx_layer("LayerElementColor", "ByVertice", "Direct", "Colors", colors, True),
        fbx_layer("LayerElementMaterial", "ByPolygon", "IndexToDirect", "Materials", [0, 0, 0, 0, 1, 1], True)]
    template = FbxRecord("ObjectType", [fbx_s("Material")], [
        FbxRecord("Count", [fbx_i(2)]),
        FbxRecord("PropertyTemplate", [fbx_s("FbxSurfaceLambert")], [fbx_props70(
            fbx_p("DiffuseColor", "Color", 0.0, 1.0, 0.0))])])
    with open(os.path.join(HERE, "image.png"), "rb") as f:
        picture = f.read()
    null = "Null"
    write("fbx/scene.fbx", fbx_scene(7700, fbx_global(), [
        fbx_geometry(10, "box", cube, faces, box_layers, True),
        fbx_model(20, "box"),
        fbx_model(21, "pivot", null, fbx_p("Lcl Rotation", "Lcl Rotation", 0.0, 90.0, 0.0),
                  fbx_p("RotationPivot", "Vector3D", 100.0, 0.0, 0.0)),
        fbx_model(22, "scaled", null, fbx_p("Lcl Scaling", "Lcl Scaling", 2.0, 2.0, 2.0),
                  fbx_p("ScalingPivot", "Vector3D", 0.0, 50.0, 0.0), fbx_p("ScalingOffset", "Vector3D", 10.0, 0.0, 0.0)),
        fbx_model(23, "pre", null, fbx_p("RotationActive", "bool", 1),
                  fbx_p("PreRotation", "Vector3D", 0.0, 0.0, 90.0), fbx_p("Lcl Rotation", "Lcl Rotation", 90.0, 0.0, 0.0)),
        fbx_model(24, "inactive", null, fbx_p("RotationActive", "bool", 0), fbx_p("RotationOrder", "enum", 5),
                  fbx_p("PreRotation", "Vector3D", 0.0, 0.0, 90.0), fbx_p("Lcl Rotation", "Lcl Rotation", 90.0, 90.0, 0.0)),
        fbx_model(25, "zyx", null, fbx_p("RotationActive", "bool", 1), fbx_p("RotationOrder", "enum", 5),
                  fbx_p("Lcl Rotation", "Lcl Rotation", 90.0, 90.0, 0.0)),
        fbx_model(26, "tip", null, fbx_p("Lcl Translation", "Lcl Translation", 0.0, 200.0, 0.0)),
        fbx_model(27, "instance", "Mesh", fbx_p("Lcl Translation", "Lcl Translation", 300.0, 0.0, 0.0)),
        fbx_model(28, "moved", "Mesh", fbx_p("GeometricTranslation", "Vector3D", 0.0, 100.0, 0.0)),
        fbx_material(30, "shiny", "phong", fbx_p("DiffuseColor", "Color", 0.0, 0.0, 1.0),
                     fbx_p("SpecularColor", "Color", 1.0, 1.0, 1.0), fbx_p("SpecularFactor", "Number", 0.5),
                     fbx_p("ShininessExponent", "Number", 32.0), fbx_p("Opacity", "Number", 0.25)),
        fbx_material(31, "templated", "lambert", fbx_p("TransparentColor", "Color", 1.0, 1.0, 1.0),
                     fbx_p("TransparencyFactor", "Number", 0.5)),
        fbx_texture(40, "embedded"),
        fbx_video(50, "embedded", "C:/elsewhere/picture.png", picture),
        fbx_texture(41, "file", "D:/nowhere/image.png", "..\\image.png")],
        [(20, 0), (27, 0), (28, 0), (10, 20), (30, 20), (31, 20), (21, 20), (22, 20), (23, 20), (24, 20), (25, 20),
         (26, 21), (10, 27), (30, 27), (31, 27), (10, 28), (30, 28), (31, 28), (40, 30, "DiffuseColor"), (50, 40),
         (41, 31, "DiffuseColor")],
        [template]))

    # 3ds Max's axes (z up, y to the back) in metres: a triangle 2 m high, its node turned 90 degrees around z
    write("fbx/zup.fbx", fbx_scene(7500, fbx_global(up=2, front=1, front_sign=-1, unit=100.0), [
        fbx_geometry(10, "tri", [(0, 0, 0), (1, 0, 0), (0, 0, 2)], [[0, 1, 2]], [], False),
        fbx_model(20, "up", "Mesh", fbx_p("Lcl Translation", "Lcl Translation", 0.0, 1.0, 3.0),
                  fbx_p("Lcl Rotation", "Lcl Rotation", 0.0, 0.0, 90.0)),
        fbx_material(30, "plain", "lambert")],
        [(20, 0), (10, 20), (30, 20)]))

    # x to the left: a left-handed file, mirrored into the engine's axes
    write("fbx/mirrored.fbx", fbx_scene(7700, fbx_global(coord_sign=-1), [
        fbx_geometry(10, "tri", [(0, 0, 0), (100, 0, 0), (0, 100, 0)], [[0, 1, 2]], [], True),
        fbx_model(20, "tri"),
        fbx_material(30, "plain", "lambert")],
        [(20, 0), (10, 20), (30, 20)]))

    # the layers' mappings: by control point (normals indexed), by corner (colours indexed), all the same;
    # and an L-shaped hexagon (concave) without normals
    ell = [(0, 0, 0), (200, 0, 0), (200, 100, 0), (100, 100, 0), (100, 200, 0), (0, 200, 0)]
    write("fbx/mappings.fbx", fbx_scene(7700, fbx_global(), [
        fbx_geometry(10, "byvertex", [(0, 0, 0), (100, 0, 0), (100, 100, 0), (0, 100, 0)], [[0, 1, 2], [0, 2, 3]], [
            fbx_layer("LayerElementNormal", "ByVertice", "IndexToDirect", "Normals", [0, 0, 1], True,
                      "NormalsIndex", [0, 0, 0, 0]),
            fbx_layer("LayerElementUV", "ByVertice", "Direct", "UV", [0, 0, 1, 0, 1, 1, 0, 1], True),
            fbx_layer("LayerElementColor", "ByPolygonVertex", "IndexToDirect", "Colors", [1, 1, 1, 1, 0, 0, 1, 0.5],
                      True, "ColorIndex", [0, 0, 0, 0, 0, 1]),
            fbx_layer("LayerElementMaterial", "AllSame", "IndexToDirect", "Materials", [0], True)], True),
        fbx_geometry(11, "allsame", [(0, 0, 0), (100, 0, 0), (0, 100, 0)], [[0, 1, 2]], [
            fbx_layer("LayerElementNormal", "AllSame", "Direct", "Normals", [0, 1, 0], True)], True),
        fbx_geometry(12, "concave", ell, [[0, 1, 2, 3, 4, 5]], [], True),
        fbx_model(20, "byvertex"), fbx_model(21, "allsame"), fbx_model(22, "concave"),
        fbx_material(30, "m", "lambert")],
        [(20, 0), (21, 0), (22, 0), (10, 20), (11, 21), (12, 22), (30, 20), (30, 21), (30, 22)]))

    # what is left out: a camera, an animation curve, a skin, normals by edge, a corner past the vertices,
    # a missing image, a bump texture, a polygon whose material slot the model doesn't have
    write("fbx/problems.fbx", fbx_scene(7700, fbx_global(), [
        fbx_object("NodeAttribute", 200, "camera", "Camera", []),
        fbx_object("AnimationCurve", 201, "", "", [FbxRecord("Default", [fbx_d(0.0)])]),
        fbx_object("Deformer", 202, "skin", "Skin", []),
        fbx_geometry(10, "bad", [(0, 0, 0), (100, 0, 0), (0, 100, 0)], [[0, 1, 2], [0, 1, 5]], [
            fbx_layer("LayerElementNormal", "ByEdge", "Direct", "Normals", [0, 0, 1] * 3, False),
            fbx_layer("LayerElementMaterial", "ByPolygon", "IndexToDirect", "Materials", [0, 3], False)], False),
        fbx_model(20, "bad"),
        fbx_material(30, "missing", "lambert"),
        fbx_texture(40, "gone", "gone.png", "gone.png"),
        fbx_texture(41, "bumpy", "image.png", "..\\image.png")],
        [(20, 0), (10, 20), (30, 20), (40, 30, "DiffuseColor"), (41, 30, "Bump")]))

    write("fbx/ascii.fbx", b"; FBX 7.4.0 project file\n; ----------------------------------------------------\n\n"
                           b"FBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n}\n")
    old = bytearray(fbx_scene(7400, fbx_global(), [], []))
    old[23:27] = struct.pack("<I", 6100)
    write("fbx/old.fbx", bytes(old))
    with open(os.path.join(HERE, "fbx", "scene.fbx"), "rb") as f:
        write("fbx/truncated.fbx", f.read()[:300])


class UPackage:
    """A small writer of Unreal Engine 4 packages (.uasset), as the engine's
    reader expects them: the summary, the names, imports and exports, each
    export's data (from a function, so it can add names and bulk data), and
    the bulk data at the end of the file. version is FileVersionUE4."""

    def __init__(self, version=517, legacy=-7, flags=0, licensee=0, compressed_chunks=0, custom=((0x29E575DD, 0xE0A34627, 0x9D10D276, 0x232CDCEA, 17),)):
        self.version = version
        self.legacy = legacy
        self.flags = flags
        self.licensee = licensee
        self.compressed_chunks = compressed_chunks
        self.custom = custom
        self.names = []
        self.imports = []
        self.exports = []
        self.bulk = b""

    def name_index(self, s):
        if s not in self.names:
            self.names.append(s)
        return self.names.index(s)

    def fname(self, s, number=0):
        return struct.pack("<ii", self.name_index(s), number)

    def add_import(self, class_package, class_name, outer, name):
        """returns the import's package index (negative)"""
        self.imports.append((class_package, class_name, outer, name))
        return -len(self.imports)

    def add_export(self, class_index, outer, name, data, object_flags=0x1):
        """data(pkg, offset) gives the export's bytes; offset is where they start in the file"""
        self.exports.append((class_index, outer, name, data, object_flags))
        return len(self.exports)

    def add_bulk(self, payload):
        """bulk data at the end of the file; returns its offset from the bulk data's start"""
        offset = len(self.bulk)
        self.bulk += payload
        return offset

    def summary(self, offsets):
        v = self.version
        b = struct.pack("<Ii", 0x9E2A83C1, self.legacy)
        if self.legacy != -4:
            b += struct.pack("<i", 864)
        b += struct.pack("<ii", v, self.licensee)
        b += struct.pack("<i", len(self.custom))
        for key in self.custom:
            b += struct.pack("<IIIIi", *key)
        b += struct.pack("<i", offsets["total"])
        b += ufstring("None")
        b += struct.pack("<I", self.flags)
        b += struct.pack("<ii", len(self.names), offsets["names"])
        if v >= 516 and not self.flags & 0x80000000:
            b += ufstring("ABCDEF")
        if v >= 459:
            b += struct.pack("<ii", 0, 0)
        b += struct.pack("<ii", len(self.exports), offsets["exports"])
        b += struct.pack("<ii", len(self.imports), offsets["imports"])
        b += struct.pack("<i", 0)  # depends
        if v >= 384:
            b += struct.pack("<ii", 0, 0)
        if v >= 510:
            b += struct.pack("<i", 0)
        b += struct.pack("<i", 0)  # thumbnails
        b += struct.pack("<IIII", 0x11111111, 0x22222222, 0x33333333, 0x44444444)
        b += struct.pack("<i", 1) + struct.pack("<ii", len(self.exports), len(self.names))
        for changelist in (7053642, 5660361):
            b += struct.pack("<HHHI", 4, 22, 3 if changelist == 7053642 else 0, changelist) + ufstring("++UE4+Release-4.22")
        b += struct.pack("<I", 0)  # compression flags
        b += struct.pack("<i", self.compressed_chunks) + b"\0" * 16 * self.compressed_chunks
        b += struct.pack("<I", 0)  # package source
        b += struct.pack("<i", 0)  # additional packages
        if self.legacy > -7:
            b += struct.pack("<i", 0)
        b += struct.pack("<i", 0)  # asset registry
        b += struct.pack("<q", offsets["bulk"])
        b += struct.pack("<i", 0)  # world tile info
        b += struct.pack("<i", 0)  # chunk ids
        if v >= 507:
            b += struct.pack("<ii", -1, 0)
        return b

    def tables(self, export_offsets, sizes):
        v = self.version
        names = b""
        for n in self.names:
            names += ufstring(n)
            if v >= 504:
                names += struct.pack("<HH", 0, 0)
        imports = b""
        for class_package, class_name, outer, name in self.imports:
            imports += self.fname(class_package) + self.fname(class_name) + struct.pack("<i", outer) + self.fname(name)
        exports = b""
        for i, (class_index, outer, name, data, object_flags) in enumerate(self.exports):
            e = struct.pack("<ii", class_index, 0)
            if v >= 508:
                e += struct.pack("<i", 0)
            e += struct.pack("<i", outer) + self.fname(name) + struct.pack("<I", object_flags)
            if v >= 511:
                e += struct.pack("<qq", sizes[i], export_offsets[i])
            else:
                e += struct.pack("<ii", sizes[i], export_offsets[i])
            e += struct.pack("<iii", 0, 0, 0) + b"\0" * 16 + struct.pack("<I", 0)
            if v >= 365:
                e += struct.pack("<i", 0)
            if v >= 485:
                e += struct.pack("<i", 1 if i == 0 else 0)
            if v >= 507:
                e += struct.pack("<iiiii", -1, 0, 0, 0, 0)
            exports += e
        return names, imports, exports

    def bytes(self):
        # the names an export's data uses are only known once it is written,
        # and its offset only once the tables' sizes are known: written twice
        n = len(self.exports)
        datas = [d(self, 0) for (_, _, _, d, _) in self.exports]
        self.bulk = b""
        for i in range(2):
            names, imports, exports = self.tables([0] * n, [len(d) for d in datas])
            offsets = {"total": 0, "names": 0, "imports": 0, "exports": 0, "bulk": 0}
            head = len(self.summary(offsets))
            offsets["names"] = head
            offsets["imports"] = head + len(names)
            offsets["exports"] = offsets["imports"] + len(imports)
            offsets["total"] = offsets["exports"] + len(exports)
            starts = []
            pos = offsets["total"]
            self.bulk = b""
            datas = []
            for (_, _, _, d, _) in self.exports:
                starts.append(pos)
                data = d(self, pos)
                datas.append(data)
                pos += len(data)
            offsets["bulk"] = pos
        names, imports, exports = self.tables(starts, [len(d) for d in datas])
        return self.summary(offsets) + names + imports + exports + b"".join(datas) + self.bulk + struct.pack("<I", 0x9E2A83C1)

    # tagged properties
    def tag(self, name, typ, value, extra=b"", index=0, guid=None):
        b = self.fname(name) + self.fname(typ) + struct.pack("<ii", len(value), index) + extra
        if self.version >= 503:
            b += b"\0" if guid is None else b"\1" + guid
        return b + value

    def struct_extra(self, struct_name):
        return self.fname(struct_name) + (b"\0" * 16 if self.version >= 441 else b"")

    def p_int(self, name, v, index=0): return self.tag(name, "IntProperty", struct.pack("<i", v), index=index)
    def p_float(self, name, v): return self.tag(name, "FloatProperty", struct.pack("<f", v))
    def p_bool(self, name, v): return self.tag(name, "BoolProperty", b"", bytes([1 if v else 0]))
    def p_name(self, name, v, number=0): return self.tag(name, "NameProperty", self.fname(v, number))
    def p_str(self, name, v): return self.tag(name, "StrProperty", ufstring(v))
    def p_object(self, name, index): return self.tag(name, "ObjectProperty", struct.pack("<i", index))
    def p_struct(self, name, struct_name, value): return self.tag(name, "StructProperty", value, self.struct_extra(struct_name))
    def p_enum(self, name, enum, v): return self.tag(name, "EnumProperty", self.fname(v), self.fname(enum))
    def p_byte_enum(self, name, enum, v): return self.tag(name, "ByteProperty", self.fname(v), self.fname(enum))
    def p_array(self, name, inner, count, values): return self.tag(name, "ArrayProperty", struct.pack("<i", count) + values, self.fname(inner))
    def p_struct_array(self, name, struct_name, elements):
        inner = b"".join(elements)
        element_tag = self.fname(name) + self.fname("StructProperty") + struct.pack("<ii", len(inner), 0) + self.struct_extra(struct_name)
        if self.version >= 503:
            element_tag += b"\0"
        return self.p_array(name, "StructProperty", len(elements), element_tag + inner)
    def p_map(self, name, key, value, pairs):
        return self.tag(name, "MapProperty", struct.pack("<ii", 0, len(pairs)) + b"".join(k + v for k, v in pairs), self.fname(key) + self.fname(value))
    def p_set(self, name, inner, elements):
        return self.tag(name, "SetProperty", struct.pack("<ii", 0, len(elements)) + b"".join(elements), self.fname(inner))
    def none(self): return self.fname("None")


def ufstring(s):
    """an FString: Latin-1 with a positive length, else UTF-16 with a negative one, each with its terminating zero"""
    try:
        data = s.encode("latin-1")
        return struct.pack("<i", len(data) + 1) + data + b"\0"
    except UnicodeEncodeError:
        data = s.encode("utf-16-le")
        return struct.pack("<i", -(len(data) // 2 + 1)) + data + b"\0\0"


def ue_vector(x, y, z): return struct.pack("<fff", x, y, z)


def ue_bulk_header(flags, count, size, offset):
    return struct.pack("<IiiQ", flags, count, size, offset)


def ue_compressed(payload, block=0x20000):
    """Unreal's chunked zlib: the tag and the block size, the whole's sizes, each block's sizes, the blocks"""
    blocks = [zlib.compress(payload[i:i + block]) for i in range(0, len(payload), block)]
    head = struct.pack("<qqqq", 0x9E2A83C1, block, sum(len(b) for b in blocks), len(payload))
    for i, b in enumerate(blocks):
        head += struct.pack("<qq", len(b), len(payload[i * block:(i + 1) * block]))
    return head + b"".join(blocks)


def ue_properties_package(version=517):
    """an object with every kind of property, a subobject, asset import data
    and a class default; bulk data inline and at the end of the file"""
    pkg = UPackage(version)
    script = pkg.add_import("/Script/CoreUObject", "Package", 0, "/Script/Test")
    thing_class = pkg.add_import("/Script/CoreUObject", "Class", script, "TestObject")
    import_data_class = pkg.add_import("/Script/CoreUObject", "Class", script, "AssetImportData")
    game = pkg.add_import("/Script/CoreUObject", "Package", 0, "/Game/Textures/T_Test")
    texture = pkg.add_import("/Script/Engine", "Texture2D", game, "T_Test")
    maps = version >= 509

    def thing(p, offset):
        b = p.p_int("Count", 42)
        b += p.p_int("Slots", 7, index=2)
        b += p.tag("Small", "Int8Property", struct.pack("<b", -5))
        b += p.tag("Medium", "Int16Property", struct.pack("<h", -300))
        b += p.tag("Big", "Int64Property", struct.pack("<q", -5000000000))
        b += p.tag("Word", "UInt16Property", struct.pack("<H", 65000))
        b += p.tag("Flags", "UInt32Property", struct.pack("<I", 4000000000))
        b += p.tag("Huge", "UInt64Property", struct.pack("<Q", 2 ** 40))
        b += p.p_float("Scale", 1.5)
        b += p.tag("Precise", "DoubleProperty", struct.pack("<d", 0.1))
        b += p.p_bool("bVisible", True)
        b += p.p_bool("bHidden", False)
        b += p.tag("Plain", "ByteProperty", b"\x07", p.fname("None"))
        b += p.p_byte_enum("Format", "ETextureSourceFormat", "TSF_BGRA8")
        b += p.p_enum("Mobility", "EComponentMobility", "EComponentMobility::Movable")
        b += p.p_name("Tag", "Lamp", 3)
        b += p.p_str("Label", "Lobby")
        b += p.p_str("Wide", "Grüße → \U0001F600")
        b += p.tag("Title", "TextProperty", struct.pack("<Ib", 0, 0) + ufstring("NS") + ufstring("KEY") + ufstring("Abandoned"))
        b += p.tag("Plaque", "TextProperty", struct.pack("<Ibi", 2, -1, 1) + ufstring("Same everywhere"))
        b += p.tag("Formatted", "TextProperty", struct.pack("<Ib", 0, 2) + struct.pack("<Ib", 0, 0) + ufstring("") + ufstring("") + ufstring("{0} of {1}")
                   + struct.pack("<i", 2) + struct.pack("<bq", 0, 3) + struct.pack("<b", 4) + struct.pack("<Ibi", 0, -1, 1) + ufstring("five"))
        b += p.p_object("Texture", texture)
        b += p.p_object("Child", 2)
        b += p.p_object("Nothing", 0)
        soft = p.fname("/Game/Meshes/SM_Bed.SM_Bed") + (ufstring("") if version >= 514 else b"")
        if version < 514:
            soft = ufstring("/Game/Meshes/SM_Bed.SM_Bed")
        b += p.tag("Mesh", "SoftObjectProperty", soft)
        b += p.p_struct("Location", "Vector", ue_vector(100, -200, 50))
        b += p.p_struct("Rotation", "Rotator", struct.pack("<fff", 10, 90, -5))
        b += p.p_struct("Tint", "LinearColor", struct.pack("<ffff", 1, 0.5, 0.25, 1))
        b += p.p_struct("Paint", "Color", bytes([30, 20, 10, 255]))
        b += p.p_struct("Id", "Guid", struct.pack("<IIII", 0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x0000FFFF))
        b += p.p_struct("Bounds", "Box", ue_vector(-1, -2, -3) + ue_vector(4, 5, 6) + b"\1")
        b += p.p_struct("Settings", "TestSettings", p.p_float("Radius", 250) + p.p_struct("Offset", "Vector", ue_vector(1, 2, 3)) + p.none())
        b += p.p_struct("LodScreenSize", "PerPlatformFloat", struct.pack("<ifi", 0, 0.5, 0))
        b += p.p_array("Numbers", "IntProperty", 3, struct.pack("<iii", 1, 2, 3))
        b += p.p_array("Names", "NameProperty", 2, p.fname("A") + p.fname("B"))
        b += p.p_array("Bytes", "ByteProperty", 3, b"\1\2\3")
        b += p.p_array("Formats", "ByteProperty", 2, p.fname("TSF_G8") + p.fname("TSF_RGBA16"))
        b += p.p_struct_array("Points", "Vector", [ue_vector(1, 0, 0), ue_vector(0, 1, 0)])
        b += p.p_struct_array("MaterialSlots", "TestSlot", [p.p_name("SlotName", "lambert1") + p.p_object("Material", texture) + p.none(),
                                                    p.p_name("SlotName", "lambert2") + p.none()])
        if maps:
            b += p.p_set("Ids", "IntProperty", [struct.pack("<i", 5), struct.pack("<i", 9)])
            b += p.p_map("Lookup", "StrProperty", "IntProperty", [(ufstring("one"), struct.pack("<i", 1)), (ufstring("two"), struct.pack("<i", 2))])
            b += p.p_map("Sections", "UInt32Property", "StructProperty", [(struct.pack("<I", 0), p.p_int("MaterialIndex", 4) + p.none())])
            b += p.p_map("ByGuid", "StructProperty", "BoolProperty", [(struct.pack("<IIII", 1, 2, 3, 4), b"\1")])
        b += p.p_int("Last", -1)
        b += p.none()
        b += struct.pack("<i", 0)  # no guid
        native = struct.pack("<i", 1234)
        # inline bulk data: the payload right after its header
        inline = b"inline bulk data"
        start = offset + len(b) + len(native)
        native += ue_bulk_header(0x40, len(inline), len(inline), start + 20) + inline
        # bulk data at the end of the file
        tail = bytes(range(64))
        native += ue_bulk_header(0x01, len(tail), len(tail), p.add_bulk(tail))
        native += struct.pack("<i", 0)
        return b + native

    def sub(p, offset):
        return p.p_float("Intensity", 3.0) + p.none() + struct.pack("<i", 0)

    def import_data(p, offset):
        return ufstring('[{ "RelativeFilename" : "SM_Bed.fbx" }]') + p.p_bool("bCombineMeshes", True) + p.none() + struct.pack("<i", 0)

    def default(p, offset):
        # a class default: no guid after the properties
        return p.p_int("Count", 1) + p.none() + struct.pack("<i", 99)

    pkg.add_export(thing_class, 0, "Thing", thing)
    pkg.add_export(thing_class, 1, "Sub", sub)
    pkg.add_export(import_data_class, 1, "AssetImportData_0", import_data)
    pkg.add_export(thing_class, 0, "Default__TestObject", default, object_flags=0x11)
    return pkg.bytes()


def ue_texture_package():
    """a texture whose source (200,000 bytes) is compressed in two blocks at the end of the file"""
    pkg = UPackage()
    engine = pkg.add_import("/Script/CoreUObject", "Package", 0, "/Script/Engine")
    texture_class = pkg.add_import("/Script/CoreUObject", "Class", engine, "Texture2D")
    payload = bytes((i * 7 + i // 1000) % 251 for i in range(200000))
    compressed = ue_compressed(payload)

    def texture(p, offset):
        source = p.p_int("SizeX", 16) + p.p_int("SizeY", 8) + p.p_bool("bPNGCompressed", True) + p.p_byte_enum("Format", "ETextureSourceFormat", "TSF_BGRA8") + p.none()
        b = p.p_struct("Source", "TextureSource", source) + p.none()
        b += struct.pack("<i", 0) + b"\0\0"  # no guid; strip flags
        b += ue_bulk_header(0x03, len(payload), len(compressed), p.add_bulk(compressed))
        return b + struct.pack("<i", 0)

    pkg.add_export(texture_class, 0, "T_Test", texture)
    return pkg.bytes()


def ue_problems_package():
    """properties that can't be read between ones that can, and an object whose tags are damaged"""
    pkg = UPackage()
    script = pkg.add_import("/Script/CoreUObject", "Package", 0, "/Script/Test")
    thing_class = pkg.add_import("/Script/CoreUObject", "Class", script, "TestObject")

    def thing(p, offset):
        b = p.p_int("First", 1)
        b += p.tag("Fancy", "FancyProperty", b"\0" * 6)
        b += p.tag("Broken", "NameProperty", struct.pack("<ii", 9999, 0))
        b += p.tag("Odd", "TextProperty", struct.pack("<Ib", 0, 9) + b"\0" * 4)
        b += p.tag("Short", "IntProperty", struct.pack("<ih", 5, 0))
        b += p.p_struct("Nested", "TestSettings", p.p_float("Radius", 2) + p.tag("Bad", "FancyProperty", b"\0") + p.none())
        b += p.p_int("Last", 2)
        return b + p.none() + struct.pack("<i", 0)

    def damaged(p, offset):
        return p.p_int("First", 1) + struct.pack("<ii", 5000, 0) + b"\0" * 8

    pkg.add_export(thing_class, 0, "Thing", thing)
    pkg.add_export(thing_class, 0, "Damaged", damaged)
    return pkg.bytes()


def unreal_packages():
    """The Unreal package test files (unreal/): properties.uasset (every kind
    of property, a subobject, asset import data, a class default, bulk data
    inline and at the end); old.uasset (the same at file version 502, before
    property guids, sets, maps, 64-bit export sizes and soft object paths);
    texture.uasset (a source compressed in two blocks); problems.uasset
    (properties that can't be read); files the reader refuses;
    project.zip (a project's folders in a zip); and the importer's project
    (unreal_import/, ue_import_project)."""
    os.makedirs(os.path.join(HERE, "unreal"), exist_ok=True)
    props = ue_properties_package()
    write("unreal/properties.uasset", props)
    write("unreal/old.uasset", ue_properties_package(502))
    write("unreal/texture.uasset", ue_texture_package())
    write("unreal/problems.uasset", ue_problems_package())
    empty = lambda **kw: UPackage(**kw).bytes()
    write("unreal/ue5.uasset", empty(legacy=-8))
    write("unreal/unversioned.uasset", empty(version=0))
    write("unreal/newer.uasset", empty(version=600))
    write("unreal/cooked.uasset", empty(flags=0x80000000))
    write("unreal/compressed.uasset", empty(compressed_chunks=1))
    write("unreal/notapackage.uasset", b"This is a text file, not a package.\n")
    write("unreal/truncated.uasset", props[:100])
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        # a fixed date, so the file comes out the same each time
        for name, data in (("Test.uproject", b'{ "EngineAssociation": "4.22" }\n'), ("Content/Props/Thing.uasset", props),
                           ("Content/Maps/", b""), ("Content/Readme.txt", b"not a package\n")):
            z.writestr(zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED)
    write("unreal/project.zip", buf.getvalue())
    ue_import_project()


def png16(pixels):
    """16 bits per channel RGBA (colour type 6), no filtering; pixels give 16-bit values"""
    height = len(pixels)
    width = len(pixels[0])
    raw = b"".join(b"\0" + b"".join(struct.pack(">HHHH", *p) for p in row) for row in pixels)
    return (b"\x89PNG\r\n\x1a\n"
            + png_chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 16, 6, 0, 0, 0))
            + png_chunk(b"IDAT", zlib.compress(raw))
            + png_chunk(b"IEND", b""))


def ue_mesh_description(positions, instances, polygons, group_names, uv_channels=1, colors=False):
    """A mesh description as UE 4.22 writes it into a static mesh's bulk data.
    positions: Unreal's (x, y, z) in cm; instances: (vertex, normal, [uv per
    channel], colour); polygons: (corners, group); group_names: each group's
    ImportedMaterialSlotName."""
    def bits(n):
        words = (n + 31) // 32
        data = bytearray(words * 4)
        for i in range(n):
            data[i // 8] |= 1 << (i % 8)
        return struct.pack("<i", n) + bytes(data)

    def attribute(name, kind, elements, indices, default):
        b = ufstring(name) + struct.pack("<iii", kind, elements, len(indices))
        for values in indices:
            b += values
        return b + default + struct.pack("<i", 0)

    def floats(size, rows):
        return struct.pack("<ii", size, len(rows)) + b"".join(struct.pack("<%df" % (size // 4), *r) for r in rows)

    b = bits(len(positions))
    b += bits(len(instances)) + b"".join(struct.pack("<i", i[0]) for i in instances)
    b += bits(0)  # no edges
    b += bits(len(polygons))
    for corners, group in polygons:
        b += struct.pack("<i", len(corners)) + b"".join(struct.pack("<i", c) for c in corners) + struct.pack("<i", group)
    b += bits(len(group_names))
    # the attribute sets: vertices, instances, edges, polygons, groups
    b += struct.pack("<ii", len(positions), 1)
    b += attribute("Position ", 1, len(positions), [floats(12, positions)], b"\0" * 12)
    n = len(instances)
    b += struct.pack("<ii", n, 3 if colors else 2)
    b += attribute("TextureCoordinate", 2, n, [floats(8, [i[2][c] for i in instances]) for c in range(uv_channels)], b"\0" * 8)
    b += attribute("Normal", 1, n, [floats(12, [i[1] for i in instances])], b"\0" * 12)
    if colors:
        b += attribute("Color", 0, n, [floats(16, [i[3] for i in instances])], struct.pack("<4f", 1, 1, 1, 1))
    b += struct.pack("<ii", 0, 0)
    b += struct.pack("<ii", len(polygons), 0)
    names = struct.pack("<i", len(group_names)) + b"".join(ufstring(s) for s in group_names)
    b += struct.pack("<ii", len(group_names), 1)
    b += attribute("ImportedMaterialSlotName", 6, len(group_names), [names], ufstring("None"))
    return b


def ue_engine_imports(pkg):
    engine = pkg.add_import("/Script/CoreUObject", "Package", 0, "/Script/Engine")
    return lambda cls: pkg.add_import("/Script/CoreUObject", "Class", engine, cls)


def ue_asset_import(pkg, path, cls):
    """an import of another asset: its package and the object in it"""
    package = pkg.add_import("/Script/CoreUObject", "Package", 0, path)
    return pkg.add_import("/Script/Engine", cls, package, path.rsplit("/", 1)[1])


def ue_texture_asset(name, width, height, fmt, data, png_compressed=True, compression=None, srgb=None, no_alpha=False, compressed_bulk=False):
    pkg = UPackage()
    texture_class = ue_engine_imports(pkg)("Texture2D")
    payload = ue_compressed(data) if compressed_bulk else data

    def texture(p, offset):
        source = p.p_int("SizeX", width) + p.p_int("SizeY", height) + p.p_bool("bPNGCompressed", png_compressed)
        source += p.p_byte_enum("Format", "ETextureSourceFormat", fmt) + p.none()
        b = p.p_struct("Source", "TextureSource", source)
        if compression:
            b += p.p_byte_enum("CompressionSettings", "TextureCompressionSettings", compression)
        if srgb is not None:
            b += p.p_bool("SRGB", srgb)
        if no_alpha:
            b += p.p_bool("CompressionNoAlpha", True)
        b += p.none() + struct.pack("<i", 0) + b"\0\0"  # no guid; strip flags
        b += ue_bulk_header(0x03 if compressed_bulk else 0x01, len(data), len(payload), p.add_bulk(payload))
        return b + struct.pack("<i", 0)

    pkg.add_export(texture_class, 0, name, texture)
    return pkg.bytes()


def ue_linear_color(p, name, rgba):
    return p.p_struct(name, "LinearColor", struct.pack("<4f", *rgba))


def ue_master_material(name, textures, scalars=(), vectors=(), switches=(), blend=None, two_sided=False, cutoff=None):
    """a material with parameter expressions: textures (parameter, texture asset), scalars and
    switches (parameter, default), vectors (parameter, rgba)"""
    pkg = UPackage()
    cls = ue_engine_imports(pkg)
    material_class = cls("Material")
    texture_refs = {path: ue_asset_import(pkg, path, "Texture2D") for _, path in textures}

    def material(p, offset):
        b = b""
        if blend:
            b += p.p_byte_enum("BlendMode", "EBlendMode", blend)
        if two_sided:
            b += p.p_bool("TwoSided", True)
        if cutoff is not None:
            b += p.p_float("OpacityMaskClipValue", cutoff)
        return b + p.none() + struct.pack("<i", 0)

    pkg.add_export(material_class, 0, name, material)

    def expression(body):
        return lambda p, offset: body(p) + p.none() + struct.pack("<i", 0)

    for i, (parameter, path) in enumerate(textures):
        pkg.add_export(cls("MaterialExpressionTextureSampleParameter2D"), 1, "MaterialExpressionTextureSampleParameter2D_%d" % i,
                       expression(lambda p, parameter=parameter, path=path: p.p_name("ParameterName", parameter) + p.p_object("Texture", texture_refs[path])))
    for i, (parameter, value) in enumerate(scalars):
        pkg.add_export(cls("MaterialExpressionScalarParameter"), 1, "MaterialExpressionScalarParameter_%d" % i,
                       expression(lambda p, parameter=parameter, value=value: p.p_name("ParameterName", parameter) + p.p_float("DefaultValue", value)))
    for i, (parameter, rgba) in enumerate(vectors):
        pkg.add_export(cls("MaterialExpressionVectorParameter"), 1, "MaterialExpressionVectorParameter_%d" % i,
                       expression(lambda p, parameter=parameter, rgba=rgba: p.p_name("ParameterName", parameter) + ue_linear_color(p, "DefaultValue", rgba)))
    for i, (parameter, value) in enumerate(switches):
        pkg.add_export(cls("MaterialExpressionStaticSwitchParameter"), 1, "MaterialExpressionStaticSwitchParameter_%d" % i,
                       expression(lambda p, parameter=parameter, value=value: p.p_name("ParameterName", parameter) + p.p_bool("DefaultValue", value)))
    return pkg.bytes()


def ue_material_instance(name, parent, parent_class, textures=(), scalars=(), vectors=(), switches=()):
    """a material instance (MaterialInstanceConstant) of parent; switches: (parameter, value, override)"""
    pkg = UPackage()
    instance_class = ue_engine_imports(pkg)("MaterialInstanceConstant")
    parent_ref = ue_asset_import(pkg, parent, parent_class)
    texture_refs = {path: ue_asset_import(pkg, path, "Texture2D") for _, path in textures}

    def info(p, parameter):
        return p.p_struct("ParameterInfo", "MaterialParameterInfo", p.p_name("Name", parameter) + p.p_byte_enum("Association", "EMaterialParameterAssociation", "GlobalParameter") + p.p_int("Index", -1) + p.none())

    def instance(p, offset):
        b = p.p_object("Parent", parent_ref)
        if scalars:
            b += p.p_struct_array("ScalarParameterValues", "ScalarParameterValue", [info(p, k) + p.p_float("ParameterValue", v) + p.none() for k, v in scalars])
        if vectors:
            b += p.p_struct_array("VectorParameterValues", "VectorParameterValue", [info(p, k) + ue_linear_color(p, "ParameterValue", v) + p.none() for k, v in vectors])
        if textures:
            b += p.p_struct_array("TextureParameterValues", "TextureParameterValue", [info(p, k) + p.p_object("ParameterValue", texture_refs[v]) + p.none() for k, v in textures])
        if switches:
            elements = [info(p, k) + p.p_bool("Value", v) + p.p_bool("bOverride", o) + p.none() for k, v, o in switches]
            b += p.p_struct("StaticParameters", "StaticParameterSet", p.p_struct_array("StaticSwitchParameters", "StaticSwitchParameter", elements) + p.none())
        # what Unreal copies from the master without setting a flag: not an override
        b += p.p_struct("BasePropertyOverrides", "MaterialInstanceBasePropertyOverrides", p.p_bool("TwoSided", True) + p.none())
        return b + p.none() + struct.pack("<i", 0)

    pkg.add_export(instance_class, 0, name, instance)
    return pkg.bytes()


def ue_static_mesh(name, slots, description, sections=(), import_data=None, compressed_bulk=False, generate_lightmap_uvs=None):
    """a static mesh: slots (slot name, material path or None, material class), its mesh
    description (bulk data), sections (section, slot) of LOD 0, and the asset import data's JSON;
    generate_lightmap_uvs: LOD 0's bGenerateLightmapUVs (None: not written, Unreal's default true)"""
    pkg = UPackage()
    cls = ue_engine_imports(pkg)
    mesh_class = cls("StaticMesh")
    import_class = cls("FbxStaticMeshImportData")
    refs = [ue_asset_import(pkg, path, kind) if path else 0 for _, path, kind in slots]
    payload = ue_compressed(description) if compressed_bulk else description

    def mesh(p, offset):
        b = p.p_struct_array("StaticMaterials", "StaticMaterial", [
            p.p_object("MaterialInterface", ref) + p.p_name("MaterialSlotName", slot) + p.p_name("ImportedMaterialSlotName", slot) + p.none()
            for (slot, _, _), ref in zip(slots, refs)])
        if sections:
            pairs = [(struct.pack("<I", section), p.p_int("MaterialIndex", slot) + p.none()) for section, slot in sections]
            b += p.p_struct("SectionInfoMap", "MeshSectionInfoMap", p.p_map("Map", "UInt32Property", "StructProperty", pairs) + p.none())
        if generate_lightmap_uvs is not None:
            settings = p.p_bool("bGenerateLightmapUVs", generate_lightmap_uvs) + p.none()
            b += p.p_struct_array("SourceModels", "StaticMeshSourceModel", [
                p.p_struct("BuildSettings", "MeshBuildSettings", settings) + p.none()])
        if import_data:
            b += p.p_object("AssetImportData", 2)
        b += p.none() + struct.pack("<i", 0)
        # the mesh description among the class's own data
        b += struct.pack("<i", 1)
        b += ue_bulk_header(0x03 if compressed_bulk else 0x01, len(description), len(payload), p.add_bulk(payload))
        return b + struct.pack("<i", 0)

    pkg.add_export(mesh_class, 0, name, mesh)
    if import_data:
        pkg.add_export(import_class, 1, "FbxStaticMeshImportData_0",
                       lambda p, offset: ufstring(import_data) + p.none() + struct.pack("<i", 0))
    return pkg.bytes()


def ue_import_project():
    """A small Unreal project for the importer's tests (unreal_import/), with
    the mapping unreal_import/mapping.json. Textures (Content/Textures): T_Wall_B
    (BGRA8 PNG, stored blue first like Unreal's: (200, 100, 50) but the first
    pixel (10, 20, 30); CompressionNoAlpha), T_Wall_N (a normal map, DirectX
    style: (128, 200, 255)), T_Wall_ORM ((255, 128, 0), alpha 255 in the left
    half, 0 in the right; compressed bulk data), T_Leaf_A (raw G8: 255 in the
    left half, 0 in the right), T_Big_B (16-bit PNG, 8x8, (0x8000, 0x4000,
    0x2000, 0xFFFF)) and T_Unused_B (no material uses it). Materials
    (Content/Materials): M_Master (parameters Base Color, Normal, AORM,
    Roughness Amount 0.5, Color white, switch Color Overlay off), MI_Wall (its
    instance: Color (0.5, 0.25, 1), Color Overlay on, Roughness Amount 0.7, an
    unknown scalar), MI_WallChild (MI_Wall's instance: Base Color T_Big_B),
    M_Leaf (masked at 0.4, two-sided: Base Color T_Wall_B, Alpha Mask
    T_Leaf_A). Meshes (Content/Meshes): SM_Panel (from SM_Panel.fbx, which
    is there with its MD5, and the same in its mesh description: a 2 m x 1 m
    quad facing +z in slot Wall (MI_WallChild) and a triangle at z = 1 m in
    slot Leaf (M_Leaf), whose FBX material is named ns:Leaf and comes first);
    SM_Quads (only its description: a 1 m quad on the floor facing up with
    vertex colours and two UV sets in group 0, a triangle in group 1; the
    sections swap the slots, so the quad is in slot Second, Unreal's own
    WorldGridMaterial, and the triangle in First, MI_Wall; Unreal doesn't make
    its lightmap coordinates, bGenerateLightmapUVs false); SM_Stale (names
    SM_Panel.fbx with another MD5: its description, a triangle; its slot has
    no material); SM_Broken (a damaged description)."""
    import hashlib
    root = os.path.join(HERE, "unreal_import")
    if os.path.isdir(root):
        shutil.rmtree(root)
    for folder in ("Textures", "Materials", "Meshes", "Maps"):
        os.makedirs(os.path.join(root, "Content", folder))
    write("unreal_import/Test.uproject", b'{ "EngineAssociation": "4.22" }\n')

    def blue_first(rows):
        return [[(b, g, r, a) for r, g, b, a in row] for row in rows]

    wall = [[(10, 20, 30, 255) if (x, y) == (0, 0) else (200, 100, 50, 255) for x in range(4)] for y in range(2)]
    textures = {
        "T_Wall_B": ue_texture_asset("T_Wall_B", 4, 2, "TSF_BGRA8", png(blue_first(wall), 6), no_alpha=True),
        "T_Wall_N": ue_texture_asset("T_Wall_N", 4, 2, "TSF_BGRA8", png(blue_first([[(128, 200, 255, 255)] * 4] * 2), 6),
                                     compression="TC_Normalmap", srgb=False, no_alpha=True),
        "T_Wall_ORM": ue_texture_asset("T_Wall_ORM", 4, 2, "TSF_BGRA8", png(blue_first([[(255, 128, 0, 255 if x < 2 else 0) for x in range(4)]] * 2), 6),
                                       compression="TC_Masks", srgb=False, compressed_bulk=True),
        "T_Leaf_A": ue_texture_asset("T_Leaf_A", 4, 2, "TSF_G8", bytes([255, 255, 0, 0] * 2), png_compressed=False, srgb=False),
        "T_Big_B": ue_texture_asset("T_Big_B", 8, 8, "TSF_RGBA16", png16([[(0x8000, 0x4000, 0x2000, 0xFFFF)] * 8] * 8)),
        "T_Unused_B": ue_texture_asset("T_Unused_B", 4, 2, "TSF_BGRA8", png(blue_first(wall), 6)),
    }
    for name, data in textures.items():
        write("unreal_import/Content/Textures/%s.uasset" % name, data)

    tex = lambda n: "/Game/Textures/" + n
    mat = lambda n: "/Game/Materials/" + n
    write("unreal_import/Content/Materials/M_Master.uasset", ue_master_material(
        "M_Master", [("Base Color", tex("T_Wall_B")), ("Normal", tex("T_Wall_N")), ("AORM", tex("T_Wall_ORM"))],
        scalars=[("Roughness Amount", 0.5)], vectors=[("Color", (1, 1, 1, 1))], switches=[("Color Overlay", False)]))
    write("unreal_import/Content/Materials/MI_Wall.uasset", ue_material_instance(
        "MI_Wall", mat("M_Master"), "Material", scalars=[("Roughness Amount", 0.7), ("Not In Master", 2.0)],
        vectors=[("Color", (0.5, 0.25, 1, 1))], switches=[("Color Overlay", True, True)]))
    write("unreal_import/Content/Materials/MI_WallChild.uasset", ue_material_instance(
        "MI_WallChild", mat("MI_Wall"), "MaterialInstanceConstant", textures=[("Base Color", tex("T_Big_B"))],
        switches=[("Color Overlay", False, False)]))
    write("unreal_import/Content/Materials/M_Leaf.uasset", ue_master_material(
        "M_Leaf", [("Base Color", tex("T_Wall_B")), ("Alpha Mask", tex("T_Leaf_A"))], blend="BLEND_Masked", two_sided=True, cutoff=0.4))

    # SM_Panel: the engine's space (y up, metres); the FBX in cm, y up; the description in
    # Unreal's (x, z, y) in cm, its UVs from the top, its corners in the same order
    points = [(0, 0, 0), (2, 0, 0), (2, 1, 0), (0, 1, 0), (0, 0, 1), (1, 0, 1), (0, 1, 1)]
    uvs = [(0, 0), (1, 0), (1, 1), (0, 1), (0, 0), (1, 0), (0, 1)]
    fbx = fbx_scene(7400, fbx_global(), [
        fbx_geometry(10, "", [tuple(c * 100 for c in pt) for pt in points], [[0, 1, 2, 3], [4, 5, 6]], [
            fbx_layer("LayerElementNormal", "ByPolygonVertex", "Direct", "Normals", [0, 0, 1] * 7, False),
            fbx_layer("LayerElementUV", "ByPolygonVertex", "IndexToDirect", "UV", [c for uv in uvs for c in uv], False,
                      "UVIndex", list(range(7))),
            fbx_layer("LayerElementMaterial", "ByPolygon", "IndexToDirect", "Materials", [1, 0], False)], False),
        fbx_model(20, "SM_Panel"),
        fbx_material(31, "ns:Leaf", "lambert"),
        fbx_material(30, "Wall", "lambert")],
        [(20, 0), (10, 20), (31, 20), (30, 20)])
    write("unreal_import/Content/Meshes/SM_Panel.fbx", fbx)
    unreal = lambda pt: (pt[0] * 100, pt[2] * 100, pt[1] * 100)
    panel = ue_mesh_description(
        [unreal(pt) for pt in points],
        [(i, (0, 1, 0), [(uvs[i][0], 1 - uvs[i][1])], None) for i in range(7)],
        [([0, 1, 2, 3], 0), ([4, 5, 6], 1)], ["Wall", "Leaf"])
    source = '[{ "RelativeFilename" : "SM_Panel.fbx", "Timestamp" : "0", "FileMD5" : "%s", "DisplayLabelName" : "" }]'
    write("unreal_import/Content/Meshes/SM_Panel.uasset", ue_static_mesh(
        "SM_Panel", [("Wall", mat("MI_WallChild"), "MaterialInstanceConstant"), ("Leaf", mat("M_Leaf"), "Material")], panel,
        import_data=source % hashlib.md5(fbx).hexdigest(), compressed_bulk=True))

    # SM_Quads: Unreal's corners in the order that faces up once converted
    floor = [(0, 0, 0), (0, 100, 0), (100, 100, 0), (100, 0, 0), (0, 0, 50), (0, 100, 50), (100, 100, 50)]
    colors = [(1, 0, 0, 1), (0, 0.5, 0, 1), (0, 0, 1, 1), (1, 1, 1, 0.5), (1, 1, 1, 1), (1, 1, 1, 1), (1, 1, 1, 1)]
    quads = ue_mesh_description(
        floor, [(i, (0, 0, 1), [(floor[i][0] / 100, floor[i][1] / 100), (0.5, 0.5)], colors[i]) for i in range(7)],
        [([0, 1, 2, 3], 0), ([4, 5, 6], 1)], ["First", "Second"], uv_channels=2, colors=True)
    write("unreal_import/Content/Meshes/SM_Quads.uasset", ue_static_mesh(
        "SM_Quads", [("First", mat("MI_Wall"), "MaterialInstanceConstant"), ("Second", "/Engine/EngineMaterials/WorldGridMaterial", "Material")],
        quads, sections=[(0, 1), (1, 0)], generate_lightmap_uvs=False))

    triangle = ue_mesh_description([(0, 0, 0), (0, 100, 0), (100, 0, 0)], [(i, (0, 0, 1), [(0, 0)], None) for i in range(3)],
                                   [([0, 1, 2], 0)], ["Only"])
    write("unreal_import/Content/Meshes/SM_Stale.uasset", ue_static_mesh(
        "SM_Stale", [("Only", None, None)], triangle, import_data=source % ("0" * 32)))
    write("unreal_import/Content/Meshes/SM_Broken.uasset", ue_static_mesh(
        "SM_Broken", [("Only", mat("MI_Wall"), "MaterialInstanceConstant")], triangle[:len(triangle) - 9]))

    write("unreal_import/Content/Maps/L_Test.umap", ue_level())

    write("unreal_import/mapping.json", json_bytes({
        "masters": {"M_Master": {"variants": [{"when": {"Color Overlay": True}, "tint": "Color"}]}},
        "materials": {"/Game/Materials/M_Leaf": {"alphaCutoff": 0.25, "baseColorFactor": [1, 1, 1, 0.6]}}}))


def ue_level():
    """A level (Content/Maps/L_Test.umap) of the import project, for the level import.
    Unreal's units: centimetres, x forward, y right, z up. The actors, in this order:
    Panel (SM_Panel at (100, 200, 50), turned 90 degrees (yaw), scaled (1, 2, 1), in
    the folder Props/Small; MI_Wall in place of its slot 0, its own M_Leaf again in
    slot 1); Lamp (SM_Quads attached to Panel's component, 100 above it, in the folder
    Elsewhere); Mirror (SM_Quads scaled (-1, 1, 1)); Sheet (Unreal's basic Plane, its
    material MI_Wall); Floor (a mesh of the engine's map templates); Bulb (a point
    light: 20 candelas, radius 500, orange, movable, no shadows, at (0, 0, 300)); Spot
    (a spot light of 6250 unitless pointing down, a cone of 30 degrees); Window (a
    rect light of 5 candelas, barn doors at 45 degrees, 100 x 50); Sun (a directional
    light, its default intensity, LightColor (255, 128, 0), pitch -45); Sky (a sky
    light, intensity 2); Shot (a cine camera in the folder Cameras: the actor's scene
    component at (-500, 0, 170), the camera attached to it, 90 degrees across at an
    aspect of 2); Other (a camera, 60 degrees across); the foliage (two instances of
    SM_Panel, at (100, 0, 0) and (0, 100, 0), in the component's own data); Start (a
    PlayerStart); Dirt (a DecalActor, left out)."""
    pkg = UPackage()
    cls = ue_engine_imports(pkg)
    names = ["World", "Level", "StaticMeshActor", "StaticMeshComponent", "PointLight", "PointLightComponent",
             "SpotLight", "SpotLightComponent", "RectLight", "RectLightComponent", "DirectionalLight",
             "DirectionalLightComponent", "SkyLight", "SkyLightComponent", "CineCameraActor", "CineCameraComponent",
             "SceneComponent", "CameraActor", "CameraComponent", "InstancedFoliageActor",
             "FoliageInstancedStaticMeshComponent", "PlayerStart", "CapsuleComponent", "DecalActor", "DecalComponent"]
    c = {n: cls(n) for n in names}
    panel = ue_asset_import(pkg, "/Game/Meshes/SM_Panel", "StaticMesh")
    quads = ue_asset_import(pkg, "/Game/Meshes/SM_Quads", "StaticMesh")
    plane = ue_asset_import(pkg, "/Engine/BasicShapes/Plane", "StaticMesh")
    floor = ue_asset_import(pkg, "/Engine/MapTemplates/SM_Template_Map_Floor", "StaticMesh")
    wall = ue_asset_import(pkg, "/Game/Materials/MI_Wall", "MaterialInstanceConstant")
    leaf = ue_asset_import(pkg, "/Game/Materials/M_Leaf", "Material")
    vec = lambda p, name, x, y, z: p.p_struct(name, "Vector", ue_vector(x, y, z))
    rot = lambda p, name, pitch, yaw, roll: p.p_struct(name, "Rotator", struct.pack("<fff", pitch, yaw, roll))
    color = lambda p, name, r, g, b: p.p_struct(name, "Color", bytes([b, g, r, 255]))
    exports = {}

    def export(kind, outer, name, body, native=b""):
        index = pkg.add_export(c[kind], outer, name, lambda p, offset: body(p) + p.none() + struct.pack("<i", 0) + native)
        exports[name] = index
        return index

    world = export("World", 0, "L_Test", lambda p: b"")
    level = export("Level", world, "PersistentLevel", lambda p: b"")

    def actor(kind, name, label, components, folder=None, root=None):
        """components: (kind, name, body); the actor's member for each is named by the first's kind"""
        index = len(pkg.exports) + 1
        refs = {}
        def body(p):
            b = b""
            for kind_, cname, _ in components:
                member = {"StaticMeshComponent": "StaticMeshComponent", "PointLightComponent": "LightComponent",
                          "SpotLightComponent": "LightComponent", "RectLightComponent": "LightComponent",
                          "DirectionalLightComponent": "LightComponent", "SkyLightComponent": "LightComponent",
                          "CineCameraComponent": "CameraComponent", "CameraComponent": "CameraComponent"}.get(kind_)
                if member:
                    b += p.p_object(member, refs[cname])
            b += p.p_object("RootComponent", refs[root or components[0][1]])
            b += p.p_str("ActorLabel", label)
            if folder:
                b += p.p_name("FolderPath", folder)
            return b
        export(kind, level, name, body)
        for kind_, cname, cbody in components:
            native = b""
            if isinstance(cbody, tuple):
                cbody, native = cbody
            refs[cname] = export(kind_, index, cname, cbody, native)
        return refs

    panel_refs = actor("StaticMeshActor", "StaticMeshActor_0", "Panel", [("StaticMeshComponent", "PanelMesh", lambda p:
        p.p_object("StaticMesh", panel) + p.p_array("OverrideMaterials", "ObjectProperty", 2, struct.pack("<ii", wall, leaf))
        + vec(p, "RelativeLocation", 100, 200, 50) + rot(p, "RelativeRotation", 0, 90, 0) + vec(p, "RelativeScale3D", 1, 2, 1))],
        folder="Props/Small")
    actor("StaticMeshActor", "StaticMeshActor_1", "Lamp", [("StaticMeshComponent", "LampMesh", lambda p:
        p.p_object("StaticMesh", quads) + vec(p, "RelativeLocation", 0, 0, 100) + p.p_object("AttachParent", panel_refs["PanelMesh"]))],
        folder="Elsewhere")
    actor("StaticMeshActor", "StaticMeshActor_2", "Mirror", [("StaticMeshComponent", "MirrorMesh", lambda p:
        p.p_object("StaticMesh", quads) + vec(p, "RelativeLocation", 0, -300, 0) + vec(p, "RelativeScale3D", -1, 1, 1))])
    actor("StaticMeshActor", "StaticMeshActor_3", "Sheet", [("StaticMeshComponent", "SheetMesh", lambda p:
        p.p_object("StaticMesh", plane) + p.p_array("OverrideMaterials", "ObjectProperty", 1, struct.pack("<i", wall)))])
    actor("StaticMeshActor", "StaticMeshActor_4", "Floor", [("StaticMeshComponent", "FloorMesh", lambda p:
        p.p_object("StaticMesh", floor))])
    actor("PointLight", "PointLight_0", "Bulb", [("PointLightComponent", "BulbLight", lambda p:
        p.p_enum("IntensityUnits", "ELightUnits", "ELightUnits::Candelas") + p.p_float("Intensity", 20)
        + p.p_float("AttenuationRadius", 500) + color(p, "LightColor", 255, 128, 0) + p.p_bool("CastShadows", False)
        + p.p_enum("Mobility", "EComponentMobility", "EComponentMobility::Movable") + vec(p, "RelativeLocation", 0, 0, 300))])
    actor("SpotLight", "SpotLight_0", "Spot", [("SpotLightComponent", "SpotLight", lambda p:
        p.p_float("Intensity", 6250) + p.p_float("OuterConeAngle", 30) + vec(p, "RelativeLocation", 0, 0, 400)
        + rot(p, "RelativeRotation", -90, 0, 0))])
    actor("RectLight", "RectLight_0", "Window", [("RectLightComponent", "WindowLight", lambda p:
        p.p_enum("IntensityUnits", "ELightUnits", "ELightUnits::Candelas") + p.p_float("Intensity", 5)
        + p.p_float("BarnDoorAngle", 45) + p.p_float("SourceWidth", 100) + p.p_float("SourceHeight", 50))])
    actor("DirectionalLight", "DirectionalLight_0", "Sun", [("DirectionalLightComponent", "SunLight", lambda p:
        color(p, "LightColor", 255, 128, 0) + rot(p, "RelativeRotation", -45, 0, 0) + vec(p, "RelativeScale3D", 5, 5, 5))])
    actor("SkyLight", "SkyLight_0", "Sky", [("SkyLightComponent", "SkyLight", lambda p:
        p.p_float("Intensity", 2) + p.p_enum("Mobility", "EComponentMobility", "EComponentMobility::Static"))])
    shot = {}
    def shot_camera(p):
        return (p.p_float("CurrentHorizontalFOV", 90) + p.p_float("AspectRatio", 2)
                + p.p_object("AttachParent", shot["ShotRoot"]))
    shot.update(actor("CineCameraActor", "CineCameraActor_0", "Shot", [("SceneComponent", "ShotRoot", lambda p:
        vec(p, "RelativeLocation", -500, 0, 170)), ("CineCameraComponent", "ShotCamera", shot_camera)], folder="Cameras"))
    actor("CameraActor", "CameraActor_0", "Other", [("CameraComponent", "OtherCamera", lambda p:
        p.p_float("FieldOfView", 60) + vec(p, "RelativeLocation", 0, 500, 100))])
    # the instances: before them other data of the class, then the element size, the count and the matrices
    matrices = b"".join(struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, 0, 1) for x, y in ((100, 0), (0, 100)))
    foliage_native = struct.pack("<i", 2) + b"\x07" * 13 + struct.pack("<ii", 64, 2) + matrices + struct.pack("<i", 0) * 3
    actor("InstancedFoliageActor", "InstancedFoliageActor_0", "Foliage", [("SceneComponent", "FoliageRoot", lambda p: b""),
        ("FoliageInstancedStaticMeshComponent", "FoliageOfPanel", (lambda p: p.p_object("StaticMesh", panel)
         + p.p_int("NumBuiltInstances", 2) + p.p_object("AttachParent", exports["FoliageRoot"]), foliage_native))])
    actor("PlayerStart", "PlayerStart_0", "Start", [("CapsuleComponent", "StartCapsule", lambda p:
        vec(p, "RelativeLocation", 0, 0, 90))])
    actor("DecalActor", "DecalActor_0", "Dirt", [("DecalComponent", "DirtDecal", lambda p: b"")])
    return pkg.bytes()


def json_bytes(doc):
    import json
    return json.dumps(doc, indent=1).encode()


def main():
    write("image.bmp", bmp())
    write("image.png", png(PIXELS, 2))
    write("rgba.png", png([[(255, 0, 0, 255), (0, 0, 255, 0)]], 6))
    write("image.gif", gif())
    write("image.jpg", jpeg(PIXELS))
    tiffs()
    zip_archive()
    os.makedirs(os.path.join(HERE, "folder"), exist_ok=True)
    write("folder/a.txt", b"first\n")
    write("folder/b.txt", b"second\n")
    atlases()
    gltf_models()
    fbx_models()
    unreal_packages()
    sounds()
    videos()


if __name__ == "__main__":
    main()
