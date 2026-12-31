"""Package only authored source, reports and a self-contained offline preview."""
from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

root=Path(__file__).resolve().parents[1]
files=[".gitignore","README.md","ROZRUCH.md","KATALOG.md","LICENSE","Inter-OFL.txt",
       "Makefile","index.html","catalog.json","report.json","candidates.json","reports/template.json"]
allowed={".c",".h",".py",".sh",".js",".cjs",".md",".css",".html"}
for folder in ("board","src","ui","tests"):
    files.extend(str(p.relative_to(root)) for p in (root/folder).rglob("*")
                 if p.is_file() and p.suffix in allowed)
bundle=root/"SumiOS-katalog-firmware.zip"
with ZipFile(bundle,"w",compression=ZIP_DEFLATED) as out:
    for name in sorted(files):
        path=root/name
        if not path.resolve().is_relative_to(root) or path.is_symlink():
            raise ValueError(name)
        entry=ZipInfo("katalog-firmware/"+name)
        entry.external_attr=0o100644<<16
        out.writestr(entry,path.read_bytes(),compress_type=ZIP_DEFLATED)
with ZipFile(bundle) as check:
    assert check.testzip() is None
    assert len(check.namelist()) == len(set(files))
    assert not any(n.endswith((".bin",".elf",".s3bak",".s3u")) or "/private/" in n for n in check.namelist())
print(bundle.name, bundle.stat().st_size,"bytes",len(files),"files")
