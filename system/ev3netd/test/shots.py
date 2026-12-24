"""Saves the pictures "SHOT <name> <base64>" of a test log as PNG files."""
import base64, sys, zlib
from PIL import Image

for line in sys.stdin:
    if line.startswith("SHOT "):
        _, name, data = line.split()
        picture = Image.frombytes("RGBX", (178, 128), zlib.decompress(base64.b64decode(data)))
        picture.convert("L").resize((534, 384), 0).save(f"{sys.argv[1]}/{name}.png")
