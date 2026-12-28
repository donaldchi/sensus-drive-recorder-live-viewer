"""draws icon.png: a camera on its mount"""
import os
from PIL import Image, ImageDraw
S = 1024
im = Image.new("RGBA", (S, S)); d = ImageDraw.Draw(im); W = (255, 255, 255, 255)
d.rounded_rectangle((372, 90, 652, 160), 30, fill=W); d.rectangle((470, 150, 554, 320), fill=W)
d.rounded_rectangle((60, 300, 964, 860), 110, fill=W)
d.ellipse((302, 370, 722, 790), fill=(0, 0, 0, 0)); d.ellipse((352, 420, 672, 740), fill=W); d.ellipse((422, 490, 602, 670), fill=(0, 0, 0, 0))
d.ellipse((800, 390, 870, 460), fill=(225, 60, 50, 255))
im.resize((256, 256), Image.LANCZOS).save(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "icon.png"))
