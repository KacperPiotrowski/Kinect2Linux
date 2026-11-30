"""Offline regression for the RGB/XYZ diagnostic; no sensor or extra packages."""
import base64
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from xml.etree import ElementTree as ET
import zlib

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from tools.body_probe import bgrx_png, write_comparison


def decoded_rows(png):
    offset=8
    payload=[]
    while offset<len(png):
        size=struct.unpack_from(">I",png,offset)[0]
        kind=png[offset+4:offset+8]
        if kind==b"IDAT":
            payload.append(png[offset+8:offset+8+size])
        offset+=size+12
    return zlib.decompress(b"".join(payload))


class ReferenceTest(unittest.TestCase):
    def test_bgrx_channel_order(self):
        png=bgrx_png(bytes((7,13,31,255,90,80,70,0)),2,1)
        self.assertEqual(decoded_rows(png),bytes((0,31,13,7,70,80,90)))

    def test_comparison_embeds_two_independent_images(self):
        rgb=bgrx_png(bytes((7,13,31,0)),1,1)
        raw=struct.pack("<fff",0,0,2)+bytes((512*424-1)*12)
        result={"component_pixels":[0],"joints":[
            {"name":"head","parent":0,"position_m":[0,0,2],
             "height_above_floor_m":1.0}],
            "floor_up":[0,-1,0],"camera_height_m":1.0,"endpoint_pixels":[0]}
        with tempfile.TemporaryDirectory() as tmp:
            out=Path(tmp)/"test.svg"
            write_comparison(out,raw,result,rgb,{"publication_delta_ms":12.5})
            root=ET.parse(out).getroot()
            images=root.findall("{http://www.w3.org/2000/svg}image")
            self.assertEqual(len(images),2)
            embedded=images[0].attrib["{http://www.w3.org/1999/xlink}href"]
            self.assertEqual(base64.b64decode(embedded.split(",",1)[1]),rgb)
            mask=images[1].attrib["{http://www.w3.org/1999/xlink}href"]
            self.assertEqual(decoded_rows(base64.b64decode(mask.split(",",1)[1]))[1:4],
                             bytes((52,157,78)))
            self.assertIn("12.50 ms",out.read_text())
            self.assertIn("1.000 m above floor",out.read_text())
            with self.assertRaises(FileExistsError):
                write_comparison(out,raw,result,rgb,None)


if __name__=="__main__":
    unittest.main()
