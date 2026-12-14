#!/usr/bin/env python3
"""Manage the pictures shown on the display.

Pictures live as 1-bit PNG files in pictures/<category>/<name>.png, and images.h
(which the sketch compiles in) is generated from them. Image work is done by Pillow,
dithering by epaper-dithering.

Run it through the launcher, which sets up Pillow in tools/pictures/.venv:

    tools/pictures/pictures.sh            open the picture manager in your browser
    tools/pictures/pictures.sh build      regenerate images.h from pictures/
"""

import base64
import io
import json
import re
import sys
import threading
import urllib.request
import uuid
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote

import epaper_dithering as ed
from PIL import Image, ImageEnhance, ImageOps

TOOL_DIR = Path(__file__).resolve().parent
SKETCH_DIR = TOOL_DIR.parent.parent
PICTURES_DIR = SKETCH_DIR / "pictures"
HEADER = SKETCH_DIR / "images.h"
PORT = 8765

# Category -> picture size and the array Layout.h draws from
CATEGORIES = {
    "idle": {"width": 400, "height": 300, "array": "epd_bitmap_allArray",
             "label": "Idle: full screen, when no meetings are left today"},
    "meeting": {"width": 400, "height": 195, "array": "epd_bitmap_meetingArray",
                "label": "Meeting: below the banner, during a meeting"},
}

# Room for pictures: the Huge APP partition is 3 MB and the sketch without pictures
# is about 1.17 MB.
AVAILABLE_BYTES = 3 * 1024 * 1024 - 1_170_000

NAME_RE = re.compile(r"^[a-z][a-z0-9_]{0,40}$")

# Dithering algorithms offered, in the order shown. Atkinson is the default: for black-and-white
# e-ink it is the most common recommendation (crisp, high contrast); Floyd-Steinberg keeps tones
# more faithful in photos.
DITHERS = {
    "atkinson": "Atkinson",
    "floyd_steinberg": "Floyd–Steinberg",
    "burkes": "Burkes",
    "sierra": "Sierra",
    "sierra_lite": "Sierra Lite",
    "stucki": "Stucki",
    "jarvis_judice_ninke": "Jarvis–Judice–Ninke",
    "ordered": "Ordered (Bayer)",
    "dizzy": "Dizzy",
    "none": "Threshold",
}
DEFAULT_DITHER = "atkinson"
PALETTE = ed.Palette.from_srgb([((0, 0, 0), "black", "#000000"), ((255, 255, 255), "white", "#ffffff")])
PANEL_PPI = 120  # 0.212 mm pixel pitch
MAX_DOWNLOAD = 40 * 1024 * 1024

uploads = {}  # upload id -> decoded image, kept while the manager runs
originals = {}  # upload id -> (file bytes, content type), for showing downloads in the cropper


def picture_path(category, name):
    if category not in CATEGORIES or not NAME_RE.match(name):
        raise ValueError("Names use lowercase letters, digits and _, starting with a letter")
    return PICTURES_DIR / category / f"{name}.png"


def list_pictures():
    return [{"name": p.stem, "category": c}
            for c in CATEGORIES for p in sorted((PICTURES_DIR / c).glob("*.png"))]


def open_upload(data):
    """Decodes an uploaded file (any format Pillow reads) into a grayscale image on white."""
    image = Image.open(io.BytesIO(data))
    image = ImageOps.exif_transpose(image)  # respect camera orientation
    if image.mode in ("RGBA", "LA", "P"):
        image = image.convert("RGBA")
        background = Image.new("RGBA", image.size, "white")
        image = Image.alpha_composite(background, image)
    return image.convert("L")


def prepare(image, category, settings):
    """Crops, scales and adjusts an image for the category, before dithering."""
    size = (CATEGORIES[category]["width"], CATEGORIES[category]["height"])
    crop = settings.get("crop")
    if crop:
        box = [round(crop[k]) for k in ("x", "y", "width", "height")]
        image = image.crop((box[0], box[1], box[0] + box[2], box[1] + box[3]))
    image = ImageOps.fit(image, size, Image.Resampling.LANCZOS)
    image = ImageEnhance.Brightness(image).enhance(float(settings.get("brightness", 1)))
    image = ImageEnhance.Contrast(image).enhance(float(settings.get("contrast", 1)))
    image = ImageEnhance.Sharpness(image).enhance(float(settings.get("sharpness", 1)))
    if settings.get("invert"):
        image = ImageOps.invert(image)
    return image


def dither(image, mode, refine=False):
    """Dithers a prepared grayscale image to a 1-bit picture."""
    if mode not in DITHERS:
        raise ValueError(f"unknown dithering {mode}")
    options = ed.DitherOptions(mode=mode, dbs=ed.DbsParams(ppi=PANEL_PPI) if refine else None)
    result = ed.dither_image(image, PALETTE, options)  # palette indices: 0 = black, 1 = white
    return result.convert("L").convert("1", dither=Image.Dither.NONE)


def render(image, category, settings):
    """Crops, scales, adjusts and dithers an image to a 1-bit picture for the category."""
    prepared = prepare(image, category, settings)
    return dither(prepared, settings.get("dither", DEFAULT_DITHER), bool(settings.get("refine")))


def download(url):
    """Fetches an image someone dragged in from a web page."""
    if not url.startswith(("http://", "https://")):
        raise ValueError("Only http and https links can be downloaded")
    request = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0 (picture manager)"})
    with urllib.request.urlopen(request, timeout=20) as response:
        data = response.read(MAX_DOWNLOAD + 1)
    if len(data) > MAX_DOWNLOAD:
        raise ValueError("That image is larger than 40 MB")
    return data


def png_bytes(image):
    out = io.BytesIO()
    image.save(out, "PNG", optimize=True)
    return out.getvalue()


def change_category(image, dst, offset):
    """Fits a picture to another category's size: crops rows if it's taller, pads with white if
    it's shorter. offset = first row kept (cropping) or first row filled (padding)."""
    width, height = CATEGORIES[dst]["width"], CATEGORIES[dst]["height"]
    if image.height >= height:
        offset = max(0, min(offset, image.height - height))
        return image.crop((0, offset, width, offset + height))
    canvas = Image.new("1", (width, height), 1)
    canvas.paste(image, (0, max(0, min(offset, height - image.height))))
    return canvas


# ---- images.h -----------------------------------------------------------------

def build_header():
    """Writes images.h from pictures/. Returns a short summary."""
    lines = [
        "// GENERATED from the PNGs in pictures/ by tools/pictures. Don't edit by hand:",
        "// run tools/pictures/pictures.sh to add, preview and manage pictures.",
        "//",
        "// 1 bit per pixel, rows padded to whole bytes. A 0 bit is drawn black and a 1 bit",
        "// is left white (GxEPD2's drawInvertedBitmap).",
        "#pragma once",
        "",
    ]
    total = 0
    arrays = {}
    for category, info in CATEGORIES.items():
        arrays[category] = []
        for path in sorted((PICTURES_DIR / category).glob("*.png")):
            image = Image.open(path)
            if image.size != (info["width"], info["height"]):
                raise ValueError(f"{path.name} is {image.width}x{image.height}; {category} pictures "
                                 f"must be {info['width']}x{info['height']}")
            # Pillow's 1-bit layout (MSB first, 1 = white, rows padded) is what the panel expects
            data = image.convert("1", dither=Image.Dither.NONE).tobytes()
            ident = f"epd_bitmap_{category}_{path.stem}"
            lines.append(f"// pictures/{category}/{path.name}")
            lines.append(f"const unsigned char {ident} [] PROGMEM = {{")
            for i in range(0, len(data), 16):
                lines.append("\t" + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",")
            lines.append("};")
            lines.append("")
            arrays[category].append(ident)
            total += len(data)

    for category, info in CATEGORIES.items():
        names = arrays[category]
        if not names:
            raise ValueError(f"pictures/{category}/ is empty: the display needs at least one {category} picture")
        lines.append(f"// {info['label']}")
        lines.append(f"const int {info['array']}_LEN = {len(names)};")
        lines.append(f"const unsigned char* {info['array']}[{len(names)}] = {{")
        lines.extend(f"\t{n}," for n in names)
        lines.append("};")
        lines.append("")

    HEADER.write_text("\n".join(lines))
    return {"pictures": sum(len(n) for n in arrays.values()), "bytes": total, "available": AVAILABLE_BYTES}


# ---- Web UI -------------------------------------------------------------------

class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def send(self, status, body=b"", content_type="application/json"):
        if isinstance(body, (dict, list)):
            body = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def json_body(self):
        return json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")

    def state(self):
        pictures = list_pictures()
        used = sum(CATEGORIES[p["category"]]["width"] // 8 * CATEGORIES[p["category"]]["height"] for p in pictures)
        return {"pictures": pictures, "categories": CATEGORIES, "used": used, "available": AVAILABLE_BYTES,
                "dithers": DITHERS, "defaultDither": DEFAULT_DITHER}

    def guarded(handler):
        def wrapper(self):
            try:
                handler(self)
            except (ValueError, KeyError, FileNotFoundError, FileExistsError, OSError, Image.UnidentifiedImageError) as e:
                self.send(400, {"error": str(e)})
        return wrapper

    @guarded
    def do_GET(self):
        path = unquote(self.path.split("?")[0])
        if path == "/":
            self.send(200, (TOOL_DIR / "index.html").read_bytes(), "text/html; charset=utf-8")
        elif path == "/api/pictures":
            self.send(200, self.state())
        elif m := re.fullmatch(r"/api/uploads/(\w+)", path):
            self.send(200, *originals[m.group(1)])
        elif m := re.fullmatch(r"/pictures/(\w+)/(\w+)\.png", path):
            self.send(200, picture_path(*m.groups()).read_bytes(), "image/png")
        else:
            self.send(404, {"error": "not found"})

    @guarded
    def do_POST(self):
        path = unquote(self.path)
        if path == "/api/upload":
            # Raw file bytes in, upload id out
            data = self.rfile.read(int(self.headers["Content-Length"]))
            upload_id = uuid.uuid4().hex
            uploads[upload_id] = open_upload(data)
            return self.send(200, {"id": upload_id})

        data = self.json_body()
        if path == "/api/upload-url":
            upload_id = uuid.uuid4().hex
            raw = download(data["url"])
            uploads[upload_id] = open_upload(raw)
            originals[upload_id] = (raw, Image.MIME.get(Image.open(io.BytesIO(raw)).format, "application/octet-stream"))
            return self.send(200, {"id": upload_id})
        if path == "/api/preview":
            image = render(uploads[data["upload"]], data["category"], data)
            return self.send(200, png_bytes(image), "image/png")
        if path == "/api/compare":
            # Every algorithm at once (without refinement), as PNG data URLs
            prepared = prepare(uploads[data["upload"]], data["category"], data)
            return self.send(200, {mode: "data:image/png;base64," + base64.b64encode(png_bytes(dither(prepared, mode))).decode()
                                   for mode in DITHERS})

        if path == "/api/pictures":
            target = picture_path(data["category"], data["name"])
            if target.exists() and not data.get("replace"):
                raise FileExistsError(f"A {data['category']} picture called {data['name']} already exists")
            target.parent.mkdir(parents=True, exist_ok=True)
            render(uploads[data["upload"]], data["category"], data).save(target, "PNG", optimize=True)
        elif m := re.fullmatch(r"/api/pictures/(\w+)/(\w+)/(rename|move)", path):
            category, name, action = m.groups()
            source = picture_path(category, name)
            if not source.exists():
                raise FileNotFoundError(f"{category}/{name} doesn't exist")
            dst_category = data["category"] if action == "move" else category
            target = picture_path(dst_category, data["name"] if action == "rename" else name)
            if target.exists():
                raise FileExistsError(f"{dst_category}/{target.stem} already exists")
            if action == "move" and len(list(source.parent.glob("*.png"))) <= 1:
                raise ValueError(f"Can't move the last {category} picture: the display needs at least one")
            if action == "rename":
                source.rename(target)
            else:
                target.parent.mkdir(parents=True, exist_ok=True)
                change_category(Image.open(source).convert("1"), dst_category, int(data.get("offset", 0))).save(target, "PNG", optimize=True)
                source.unlink()
        else:
            return self.send(404, {"error": "not found"})
        self.rebuild()

    @guarded
    def do_DELETE(self):
        m = re.fullmatch(r"/api/pictures/(\w+)/(\w+)", unquote(self.path))
        if not m:
            return self.send(404, {"error": "not found"})
        path = picture_path(*m.groups())
        if len(list(path.parent.glob("*.png"))) <= 1:
            raise ValueError(f"Can't delete the last {m.group(1)} picture: the display needs at least one")
        path.unlink()
        self.rebuild()

    def rebuild(self):
        self.send(200, {**self.state(), "built": build_header()})


def serve():
    build_header()
    server = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    url = f"http://localhost:{PORT}/"
    print(f"Picture manager running at {url} (Ctrl-C to stop)")
    if "--no-browser" not in sys.argv:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print()


if __name__ == "__main__":
    command = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else "serve"
    if command == "build":
        s = build_header()
        print(f"images.h: {s['pictures']} pictures, {s['bytes'] / 1024:.0f} KB "
              f"of about {s['available'] / 1024:.0f} KB available")
    elif command == "serve":
        serve()
    else:
        print(__doc__)
        sys.exit(2)
