"""No test should ever put synthetic approvals in the real report directory."""
from datetime import date, timedelta
from pathlib import Path
import copy
import hashlib
import json
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

root = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/"src"))
import catalog as mod

class PolicyTests(unittest.TestCase):
    def setUp(self):
        self.base = mod.read(root/"candidates.json")
        self.item = self.base["candidates"][0]
        self.probe = dict(error=0,virtual_install_remove=True,flash_bytes=2662400,app_pages=2)
        self.report = {**{k:self.base[k] for k in ("commit","board","sumios")},
                       **{k:self.item[k] for k in ("id","sha256","version","repo","asset")},
                       "tested_on":date.today().isoformat(), "tests": dict.fromkeys(mod.TESTS,True),
                       "notes":"synthetic", "tester":"synthetic",
                       "redistribution_basis":"simulation", "approved":True}

    def state(self):
        return mod.eligibility(self.base,self.item,self.probe,self.report)

    def test_requires_physical_validation(self):
        self.assertEqual(self.state(),"approved")
        for field in ("tester","notes","tested_on","tests","board","commit","sumios","id","sha256"):
            saved=self.report.pop(field)
            self.assertNotEqual(self.state(),"approved",field)
            self.report[field]=saved
        for field in mod.TESTS:
            self.report["tests"][field]=1
            self.assertEqual(self.state(),"needs_device")
            self.report["tests"][field]=True
        self.report["tested_on"]=(date.today()+timedelta(days=1)).isoformat()
        self.assertEqual(self.state(),"needs_device")
        self.report=mod.read(root/"reports/template.json")
        self.assertEqual(self.state(),"needs_device")

    def test_exact_firmware_and_target(self):
        for name,value in [("sumios","0.1.0-alpha.99"),("commit","b"*40),("board","cardputer"),
                           ("sha256","1"*64),("id","another"),("version","9.9"),("repo","another/one"),("asset","alt.bin")]:
            original=self.report[name]
            self.report[name]=value
            self.assertNotEqual(self.state(),"approved")
            self.report[name]=original
        self.probe.update(error=5)
        self.assertEqual(self.state(),"incompatible")
        self.probe.update(error=0,virtual_install_remove=False)
        self.assertEqual(self.state(),"incompatible")

    def test_blocking(self):
        self.item["policy"]="reference"
        self.assertEqual(self.state(),"reference")
        self.item["policy"]="review"
        for field in ("approved","redistribution_basis"):
            self.report[field]=False
            self.assertEqual(self.state(),"needs_review")
            self.report[field]=True if field=="approved" else "simulation"
        self.base["withdrawn"]=[self.item["sha256"]]
        self.assertEqual(self.state(),"withdrawn")

    def test_bad_metadata(self):
        mod.validate(self.base)
        for key,bad in [("asset","../x.bin"),("asset","folder/x.bin"),("asset","a.app"),
                        ("id","C:X"),("repo","a/b/c"),("repo","https://anywhere/else"),
                        ("version",".."),("version","beta/../bad"),("sha256","a"*63),("name","ok\n"),
                        ("bytes",0),("bytes",True),("bytes",mod.LIMIT+1),("policy","auto")]:
            old=self.item[key]
            self.item[key]=bad
            self.assertRaises(ValueError,mod.validate,self.base)
            self.item[key]=old
        for k,bad in [("board","cardputer"),("schema",True),("sequence",0),("withdrawn",["x"])]:
            self.assertRaises(ValueError,mod.validate,{**self.base,k:bad})
        for key in ["asset","id","sha256"]:
            m=copy.deepcopy(self.base)
            m["candidates"][1][key]=self.item[key]
            self.assertRaises(ValueError,mod.validate,m)
        self.assertRaises(ValueError,mod.unique,[("a",1),("a",2)])

    def test_only_explicitly_approved_fields_leave_the_editor(self):
        with tempfile.TemporaryDirectory() as name, patch.object(mod,"inspect",return_value=self.probe):
            temp=Path(name)
            (temp/"reports").mkdir()
            p=temp/"reports"/(self.item["sha256"]+".json")
            self.item["url"]="https://example.invalid"
            feed,_=mod.build(self.base,temp)
            self.assertEqual(feed["firmware"],[])
            p.write_text(json.dumps(self.report))
            feed,_=mod.build(self.base,temp)
            self.assertEqual(len(feed["firmware"]),1)
            row=feed["firmware"][0]
            self.assertEqual(row["sha256"],self.item["sha256"])
            self.assertEqual(set(row),{"id","name","version","purpose","bytes","sha256",
                                       "flash_bytes","app_pages","tested_on"})
            self.assertNotIn("synthetic",json.dumps(feed))
            self.assertNotIn("https:",json.dumps(feed))
            self.base["withdrawn"].append(self.item["sha256"])
            self.assertFalse(mod.build(self.base,temp)[0]["firmware"])

    def test_byte_identity_before_probe(self):
        with tempfile.TemporaryDirectory() as name:
            path=Path(name)/self.item["asset"]
            path.write_bytes(b"b")
            self.item["bytes"]=1
            self.item["sha256"]=hashlib.sha256(b"a").hexdigest()
            with patch.object(mod.subprocess,"run") as call:
                self.assertRaises(ValueError,mod.inspect,self.item,Path(name))
                call.assert_not_called()

    @unittest.skipUnless((root/"private/probe").is_file(),"build probe first")
    def test_parser_rejects_junk(self):
        for body in [b"",b"Not an image",b"\xe9"+b"a"*256]:
            result=subprocess.check_output([root/"private/probe"],input=body)
            self.assertGreater(json.loads(result)["error"],0)

    @unittest.skipUnless((root/"private/CARDPUTER_ADV.bin").exists(),"local candidate files optional")
    def test_official_candidates_locally(self):
        catalog,report=mod.build(self.base,root)
        self.assertEqual(catalog,mod.read(root/"catalog.json"))
        self.assertEqual(report,mod.read(root/"report.json"))
        for r in report:
            self.assertTrue(r["probe"]["virtual_install_remove"])
            self.assertLessEqual(r["probe"]["app_pages"],36)
            damaged=bytearray((root/"private"/r["asset"]).read_bytes())
            damaged[r["probe"]["image_offset"]+100]^=1
            result=subprocess.check_output([root/"private/probe"],input=damaged)
            self.assertGreater(json.loads(result)["error"],0)

if __name__=="__main__":
    unittest.main()
