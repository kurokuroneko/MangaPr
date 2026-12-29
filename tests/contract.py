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
assert seen == commands,commands-seen
print("Protocol OK",api["cli_version"],api["schema_version"],sorted(seen))
