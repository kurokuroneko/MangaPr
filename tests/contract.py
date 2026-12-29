"""Black-box test of the exact files shipped to GUI developers. No printer access."""
import json
import re
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from jsonschema import Draft202012Validator as Validator

root = Path(sys.argv[1]).resolve()
exe = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else root / "mangapr.exe"
def read(path):
    return json.loads((root / path).read_bytes())

def run(cmd, data=b"", code=0):
    p = subprocess.run([exe, *cmd], cwd=root, input=data, capture_output=True, timeout=60)
    assert p.returncode == code, (p.returncode, p.stdout[:300], p.stderr[:300])
    return p.stdout

def check(validator, value):
    error = next(validator.iter_errors(value), None)
    if error:
        causes = [e for e in error.context if "result" in list(e.path)]
        raise AssertionError([(str(e.json_path),e.message[:220]) for e in (causes or [error])][:16])

info = json.loads(run(["schema"]))
api = info["result"]
assert api["protocol_version"] == info["version"] == 1
assert "MangaPr " + api["cli_version"] + " " in run(["--version"]).decode()
spec = read("native/schema.json")
assert all(api[k]==v for k,v in spec.items())
assert api["response_schema"] == read("native/response.schema.json")
project = read("native/project.schema.json")
for definition in (api["response_schema"], api["request_schema"], project):
    Validator.check_schema(definition)
if len(sys.argv)==2:
    assert api["request_schema"] == read("request.schema.json")
    assert api["response_schema"] == read("response.schema.json")
    for doc in ("README", "API", "Rendering", "Projects", "Versioning"):
        assert (root / "docs" / (doc+".md")).is_file()
    assert (root/"CHANGELOG.md").is_file()

request, response = Validator(api["request_schema"]), Validator(api["response_schema"])
assembly = Validator({"$defs":api["response_schema"]["$defs"], "$ref":"#/$defs/Assembly"})
commands = set(api["request_schema"]["discriminator"]["mapping"])
check(response, info)
seen = {"schema"}
def validate(job, reply, ok=True):
    if ok:
        check(request,job)
        assert reply.get("command")==job["command"], (job, str(reply)[:300])
        seen.add(job["command"])
    assert reply["ok"]==ok, (job,str(reply)[:300])
    check(response,reply)
    return reply.get("result")

def query(ok=True, **job):
    data = json.dumps(job, ensure_ascii=False).encode()
    reply = json.loads(run(["run","-"],data,0 if ok else 2))
    return validate(job, reply, ok)

# Check offline navigation and exercise all JSON Lines snippets without device access.
for doc in [root/"README.md",root/"CHANGELOG.md",*(root/"docs").glob("*.md")]:
    content = doc.read_text(encoding="utf-8")
    for link in re.findall(r"\]\(([^)]+)\)",content):
        if not link.startswith(("https://","http://","#")):
            assert (doc.parent/link.split("#")[0]).is_file(), (doc,link)
    for block in re.findall(r"^```jsonl\n(.*?)^```",content,re.M|re.S):
        with tempfile.TemporaryDirectory() as tmp:
            for line in block.splitlines():
                job = json.loads(line)
                if "ok" in job:
                    check(response,job)
                    continue
                check(request,job)
                if job["command"] == "printers":
                    continue
                if "output" in job:
                    job["output"] = str(Path(tmp)/Path(job["output"]).name)
                query(**job)
fixture = root/"examples/contract"
requests = (fixture/"requests.jsonl").read_bytes()
replies = [json.loads(line) for line in run(["stdio"],requests).splitlines()]
expected = [json.loads(line) for line in (fixture/"replies.jsonl").read_bytes().splitlines()]
for line, actual, golden in zip(requests.splitlines(),replies,expected,strict=True):
    job = json.loads(line)
    validate(job, actual, golden["ok"])
    check(response,golden)
    if not golden["ok"]:
        assert actual["error"]["code"] == golden["error"]["code"]
    elif job["command"] == "inspect":
        assert actual["result"]["pages"] == golden["result"]["pages"]
    else:
        assert actual == golden,job
for bad in ({"ok":True,"version":1,"command":"plan","result":{}},
            {"ok":False,"version":1,"error":{}},
            {"ok":True,"version":1,"command":"sort","result":{"order":[0]}}):
    assert not response.is_valid(bad)
broken = json.loads(json.dumps(replies[3]))
del broken["result"]["batches"][0]["items"][0]["front"][0]["box_mm"]
assert not response.is_valid(broken)
with zipfile.ZipFile(fixture/"folded.mangapr") as archive:
    check(Validator(project),json.loads(archive.read("project.json")))
    query(**json.loads(archive.read("plan.json")))
for job in api["examples"]:
    check(request,job)
assert query(command="thumbnail",input="examples/color-check.pdf",page=2)["base64"].startswith("iVBOR")
# Use synthetic success messages for both driver branches; only the denied request is sent.
query(False,command="printers",allow_printer_access=False)
for result in ({"devices":["Example"]},{"printer":{"papers":["A4"],"color":True},
               "media_names":[],"margins_mm":[2,3,2,3],"paper_mm":[210,297]}):
    check(response,dict(command="printers",ok=True,version=1,result=result))
seen.add("printers")
cal = read("examples/calibration.json")
printer = dict(read("examples/printer.json"),calibrations=[cal])
for mode in ("signature","cut-fold","quarto","mini-zine"):
    for mixed in (False,True):
        job = dict(pages=30, imposition=mode, printer=printer)
        if mixed:
            job.update(stocks=[{"paper":"A4"},{"paper":"A5","sources":"1"}],
                       print_rules=[{"source":1,"mode":"color"}])
        query(command="plan",animation=True,detail="all",**job)
        query(command="plan",detail="summary",subset={"sheets":"1-2","side":"front"},**job)
query(command="plan",pages=36,leaf_mm=[105,148],stocks=read("examples/stocks.json"),detail="all")
query(command="plan",pages=2,specials=[dict(kind="insert",source=1,back=2,trim_mm=[80,110])])
query(command="plan",pages=8,specials=[dict(kind="spread",source=1)],paper_profile="generic")
# Every slot has a matching physical verso, including mixed stock and partial output.
for mode in ("cut-stack","signature","cut-fold","quarto","mini-zine"):
    for flip in ("long","short"):
        nested = mode in ("signature","cut-fold")
        job = dict(pages=34,imposition=mode,copy_grid=[2,2],flip=flip,
                   detail="all",animation=mode!="cut-stack",subset={"sheets":[1]})
        if nested:
            job.update(signature_breaks=[10,22],stocks=[dict(paper="A4"),dict(paper="A3",sources="1")])
        p = query(command="plan",**job)
        assert p["copies"]==4 and p["subset"]["sheets"]==1
        assert p["subset"]["pdf_pages"]==(1 if mode=="mini-zine" else 2)
        if nested:
            assert [s["first"] for s in p["signatures"]]==[1,11,23]
            assert p["stocks"][1]["sheets"]==1
            assert p["batches"][1]["items"][0]["front"][0]["creep_mm"]==0
        positions = {k:[] for k in range(1,5)}
        for batch in p["batches"]:
            for sheet in batch["items"]:
                g=p["stocks"][sheet["stock_id"]-1] if nested else p
                rows,cols=g["grid"]
                assert len(sheet["front"])==rows*cols
                for i,cell in enumerate(sheet["front"]):
                    y,x=divmod(i,cols)
                    j=y*cols+cols-1-x if g["axis"]=="left-right" else (rows-1-y)*cols+x
                    if sheet["back"]:
                        assert sheet["back"][j]["copy"]==cell["copy"]
                for cell in sheet["front"]+sheet["back"]:
                    if cell["source"]:
                        positions[cell["copy"]].append(cell["source"])
                for panel in g.get("animation",{}).get("panels",[]):
                    assert sheet["front"][panel["front"]]["copy"]==1
                    if panel["back"] is not None:
                        assert sheet["back"][panel["back"]]["copy"]==1
        assert all(sorted(v)==list(range(1,35)) for v in positions.values())

multi=dict(pages=31,imposition="signature",copy_grid=[1,2],signature_breaks=[10,24],
           specials=[dict(kind="insert",source=11,trim_mm=[65,100])])
p=query(command="plan",detail="all",subset={"side":"front"},**multi)
assert [s["copy"] for s in p["inserts"]]==[1,2]
assert p["total_sheets"]==p["sheets"]+2 and p["paper_layers"]==19
assert p["inserts"][0]["after_body_leaf"]==6 and p["inserts"][1]["assembled_leaf"]==7
assert [s["copy"] for s in p["subset"]["items"][-2:]]==[1,2]
assert [s["center_blank_after"] for s in p["signatures"]]==[5,17,27]
with tempfile.TemporaryDirectory() as temp:
    folder=Path(temp)
    for test in ("feed","area","register","verify"):
        query(command="calibrate",test=test,calibration=cal,output=str(folder/(test+".pdf")))
    for i, job in enumerate([
        dict(command="proof"),
        dict(command="export",input="examples/color-check.pdf"),
        dict(command="export",pages=16,printer=printer,specials=read("examples/specials.json")),
        dict(command="export",pages=40,printer=printer,subset={"remaining":True,"completed":{"front":[1]}}),
        dict(command="export",pages=18,imposition="signature",stocks=[dict(paper="A4")]),
        dict(command="proof",printer=printer),
        dict(command="export",**multi),
        dict(command="export",**multi,subset={"sheets":[1,10,11],"side":"front"}),
    ]):
        target=folder/(str(i)+(".pdf" if i<2 else ".zip"))
        output=query(output=str(target), **job)
        assert "batches" not in output and Path(output["output"]).samefile(target)
        if i<2:
            assert target.read_bytes().startswith(b"%PDF")
        else:
            with zipfile.ZipFile(target) as z:
                check(assembly,json.loads(z.read("assembly.json")))
                assert z.testzip() is None
# Gang-up placement is measured in mm. Mirror full sheet positions, never the artwork.
demo = [dict(pages=2,leaf_mm=[148,210]),dict(pages=4,leaf_mm=[105,148])]
for flip in ("long","short"):
    packed = query(command="gang",books=demo,flip=flip)
    assert packed["sheets"]==1 and packed["pdf_pages"]==2
    sheet=packed["items"][0]
    assert sheet["pieces"][0]["rotation"]==90 and len(sheet["pieces"])==3
    assert len(sheet["cuts_mm"])==3
    for part in sheet["pieces"]:
        w,h=packed["books"][part["book"]-1]["tile_mm"]
        def transform(mat,x,y):
            a,b,c,d,e,f=mat
            assert a*d-b*c==1
            return a*x+c*y+e,b*x+d*y+f
        for x,y in [(0,0),(w,h),(w,0),(0,h)]:
            X,Y=transform(part["front_matrix"],x,y)
            assert transform(part["back_matrix"],w-x,y)==((210-X,Y) if flip=="long" else (X,297-Y))
assert query(command="gang",books=demo,rotate=False)["sheets"]==2
assert query(command="gang",books=demo,gap_mm=3)["sheets"]==2
query(False,command="gang",books=[dict(pages=8,leaf_mm=[148,210],imposition="signature")],edge_mm=4)
query(False,command="gang",books=[dict(pages=8,input="bad.pdf",leaf_mm=[90,120])])
for mode in ("cut-stack","signature","cut-fold","quarto","mini-zine"):
    job=dict(command="gang",books=[dict(pages=16,copies=2,leaf_mm=[48,65],imposition=mode),
                                   dict(pages=10,leaf_mm=[90,120])],edge_mm=3,gap_mm=2)
    p=query(**job)
    found={}
    for item in p["items"]:
        boxes=[]
        for piece in item["pieces"]:
            l,t,r,b=piece["box_mm"]
            assert l>=3 and t>=3 and r<=207 and b<=294
            assert all(x2+2<=l or r+2<=x or y2+2<=t or b+2<=y for x,y,x2,y2 in boxes)
            boxes.append([l,t,r,b])
            ids=found.setdefault((piece["book"],piece["copy"]),[])
            ids.extend(c["source"] for c in piece["front"]+piece["back"] if c["source"])
        for x,y,u,v in item["cuts_mm"]:
            assert all(max(x,u)<=l or min(x,u)>=r or max(y,v)<=t or min(y,v)>=b for l,t,r,b in boxes)
    assert sorted(found[1,1])==sorted(found[1,2])==list(range(1,17))
    assert sorted(found[2,1])==list(range(1,11))
with tempfile.TemporaryDirectory() as tmp:
    dest=Path(tmp)/"合版.zip"
    x=query(command="gang",printer=printer,books=[
        dict(input="examples/color-check.pdf",leaf_mm=[90,125],specials=[
            dict(kind="insert",source=1,trim_mm=[80,115]),dict(kind="spread",source=2)],
            print_rules=[dict(source=3,mode="color")]),
        dict(pages=8,leaf_mm=[65,100],imposition="signature",paper_profile="offset")],output=str(dest))
    assert x["requires_bundle"] and len(x["stocks"])==3 and x["manual_bundle"]
    with zipfile.ZipFile(dest) as z:
        raw=json.loads(z.read("assembly.json"))
        del x["output"]
        assert raw==x and z.testzip() is None
        assert "insert-001.pdf" in z.namelist()
        assert len([n for n in z.namelist() if n.endswith("back.pdf")])==3
# Physical limits apply once per parent, across all books and ink modes.
one=dict(paper="A4",sheets=1)
a5=dict(paper="A5",flip="short")
more=[demo[0],dict(demo[1],pages=8)]
g=query(command="gang",books=more,stocks=[one,a5])
assert [s["consumed"] for s in g["supplies"]]==[1,1]
assert g["supplies"][1]["remaining"] is None and g["requires_bundle"]
assert g["stocks"][1]["axis"]=="top-bottom"
assert [len(item["pieces"]) for item in g["items"]]==[3,2]
assert {part["book"] for part in g["items"][0]["pieces"]}=={1,2}
for sheet in g["items"]:
    stock=g["stocks"][sheet["stock_id"]-1]
    w,h=stock["paper_mm"]
    for piece in sheet["pieces"]:
        l,t,r,b=piece["box_mm"]
        assert 0<=l<r<=w and 0<=t<b<=h
        x,y=g["books"][piece["book"]-1]["tile_mm"]
        for u,v in [(0,0),(x,y),(0,y),(x,0)]:
            X,Y=transform(piece["front_matrix"],u,v)
            assert transform(piece["back_matrix"],x-u,v)==((w-X,Y) if stock["axis"]=="left-right" else (X,h-Y))
query(False,command="gang",books=more,stocks=[one])
query(False,command="gang",books=demo,stocks=[dict(one,sources="1")])
query(False,command="gang",books=demo,stocks=[dict(one,book=3,sources="1")])
different=[dict(demo[0],mode="color",paper_profile="copy"),demo[1]]
query(False,command="gang",books=different,stocks=[one])
assert query(command="gang",books=different,stocks=[dict(one,mode="color")])["sheets"]==1
assert query(command="gang",books=different,stocks=[dict(one,sheets=2)])["supplies"][0]["consumed"]==2
pin=dict(a5,book=2,sources="1",sheets=1,mode="color",paper_profile="offset")
g=query(command="gang",books=demo,stocks=[one,pin])
assert g["stocks"][1]["paper_profile"]=="offset"
assert [(p["book"],p["book_sheet"]) for p in g["items"][1]["pieces"]]==[(2,1)]
g=query(command="gang",books=more,stocks=[dict(paper=[90,90]),dict(one,orientation="landscape"),a5])
assert [s["consumed"] for s in g["supplies"]]==[0,1,1] and g["stocks"][0]["paper_mm"]==[297,210]
nested=dict(pages=12,copies=2,leaf_mm=[105,148],imposition="signature")
g=query(command="gang",books=[nested],stocks=[dict(one,thickness_mm=0.18),dict(a5,thickness_mm=0.10)])
assert [s["estimated_stack_mm"] for s in g["books"][0]["copy_details"]]==[0.92,0.6]
for item in g["items"]:
    for p in item["pieces"]:
        offset=([0,.18,.36] if p["copy"]==1 else [0,.1,.2])[p["book_sheet"]-1]
        for face in ["front","back"]:
            assert [c["creep_mm"] for c in p[face]]==[offset,-offset]
# Separate special media stay outside the shared stock budget.
special=dict(pages=8,leaf_mm=[105,148],print_rules=[dict(source=1,mode="color",paper="A4")])
g=query(command="gang",books=[special],stocks=[one])
assert len(g["stocks"])==2 and "supply_id" not in g["stocks"][1]
assert g["supplies"][0]["consumed"]==1
gang_schema=read("native/gang-project.schema.json")
Validator.check_schema(gang_schema)
with zipfile.ZipFile(fixture/"gang.mangapr") as package:
    check(Validator(gang_schema),json.loads(package.read("project.json")))
    g=query(**json.loads(package.read("plan.json")))
    assert [s["consumed"] for s in g["supplies"]]==[1,1]
# Recovery replays one actual pass, then derives pending faces for the job.
job=dict(command="gang",books=[dict(pages=8,leaf_mm=[85,120],imposition="signature"),
     dict(pages=28,leaf_mm=[85,120])],stocks=[dict(paper="A4",sheets=2),dict(paper="A5")],edge_mm=6)
full=query(**job)
options=dict(sheet_marks=True,chunk_size=2)
g=query(**job,subset=options)
part=g.pop("subset")
assert g==full and part["marked_faces"]==part["pdf_pages"]==14
assert [f["sheets"] for f in part["files"]]==[[1,2],[3,4],[5,6],[7]]
assert [f["supply_id"] for f in part["files"]]==[1,2,2,2]
assert part["items"][0]["marks"]["front"]["text"].startswith("MP-0001 FRONT")
assert {p["book"] for p in part["items"][0]["pieces"]}=={1,2}
for sheet,item in zip(g["items"],part["items"]):
    l,t,r,b=item["marks"]["front"]["box_mm"]
    for piece in sheet["pieces"]:
        x,y,u,v=piece["box_mm"]
        assert r<x or l>u or b<y or t>v
r=dict(file=2,last_good=3,damaged="4",prior_files=True)
sub=query(**job,subset=dict(options,recovery=r))["subset"]
assert sub["completed"]=={"front":[1,2,3],"back":[1,2,3]}
assert sub["pdf_pages"]==8 and sub["recovery"]["confirmed"]==[3]
for invalid in [dict(r,file=0),dict(r,file=5),dict(r,last_good=2),dict(r,damaged="1"),dict(r,damaged="3"),dict(r,fronts_ready=True)]:
    query(False,**job,subset=dict(options,recovery=invalid))
query(False,**job,subset=dict(options,recovery=r,mark="printed"))
query(False,**job,subset={"chunk_size":0})
assert query(command="gang",books=demo,subset={"sheet_marks":True})["subset"]["marked_faces"]==0
job=dict(command="plan",pages=800,subset=dict(side="back",recovery=dict(file=1,
    last_good=36,damaged="37",fronts_ready=True)))
s=query(**job)["subset"]
assert s["completed_faces"]==135 and s["pdf_pages"]==65
assert {f["side"]:f["sheets"] for f in s["files"]}=={"both":[37],"back":list(range(38,101))}
assert seen == commands,commands-seen
print("Protocol OK",api["cli_version"],api["schema_version"],sorted(seen))
