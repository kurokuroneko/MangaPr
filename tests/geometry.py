# SPDX-License-Identifier: AGPL-3.0-only
"""Deterministic black-box checks. Only the standard library and the CLI are needed."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import random
import subprocess
import tempfile
import zipfile

EPS = 1e-6
MODES = ("cut-stack", "signature", "cut-fold", "quarto", "mini-zine")


def close(a, b):
    return abs(a - b) <= EPS


def separate(a, b, gap=0):
    l, t, r, d = a
    x, y, u, v = b
    return min(r - x, u - l, d - y, v - t) <= EPS - gap


def transform(matrix, x, y):
    a, b, c, d, e, f = matrix
    assert a*d - b*c == 1 and a*a + b*b == c*c + d*d == 1
    return a*x + c*y + e, b*x + d*y + f


def replay(w, h, cuts):
    # Each guillotine cut must span exactly one rectangle left by earlier cuts.
    parts = [(0, 0, w, h)]
    for x, y, u, v in cuts:
        for i, (l, t, r, b) in enumerate(parts):
            if close(x, u) and l < x < r and close(y, t) and close(v, b):
                parts[i:i+1] = [(l, t, x, b), (x, t, r, b)]
                break
            if close(y, v) and t < y < b and close(x, l) and close(u, r):
                parts[i:i+1] = [(l, t, r, y), (l, y, r, b)]
                break
        else:
            raise AssertionError(("unreachable cut", x, y, u, v))
    return parts


def geometry(job, plan):
    edge, gap = job.get("edge_mm", 0), job.get("gap_mm", 0)
    pages, seen, consumed = defaultdict(list), Counter(), Counter()
    assert plan["sheets"] == len(plan["items"])
    for number, sheet in enumerate(plan["items"], 1):
        assert number == sheet["sheet"]
        stock = plan["stocks"][sheet["stock_id"] - 1]
        w, h = stock["paper_mm"]
        lr = (stock["flip"] == "long") == (w <= h)
        assert lr == (stock["axis"] == "left-right")
        consumed[stock.get("supply_id")] += 1
        parts = replay(w, h, sheet["cuts_mm"])
        boxes = []
        for piece in sheet["pieces"]:
            book, copy = piece["book"], piece["copy"]
            spec = job["books"][book - 1]
            seen[book, copy, piece["book_sheet"]] += 1
            box = piece["box_mm"]
            l, t, r, b = box
            assert edge-EPS <= l < r <= w-edge+EPS and edge-EPS <= t < b <= h-edge+EPS
            assert any(all(map(close, box, part)) for part in parts)
            assert all(separate(box, other, gap) for other in boxes)
            boxes.append(box)
            tw, th = plan["books"][book - 1]["tile_mm"]
            assert piece["rotation"] in ([0, 90] if job.get("rotate", True) else [0])
            for x, y in [(0, 0), (tw, 0), (0, th), (tw, th)]:
                a, d = transform(piece["front_matrix"], x, y)
                expected = (r-y, t+x) if piece["rotation"] else (l+x, t+y)
                assert all(map(close, (a, d), expected))
                mirrored = (w-a, d) if lr else (a, h-d)
                assert all(map(close, transform(piece["back_matrix"], tw-x, y), mirrored))
            assert bool(piece["back"]) == (spec.get("imposition") != "mini-zine")
            for side in ("front", "back"):
                cells = []
                for cell in piece[side]:
                    x, y, u, v = cell["box_mm"]
                    assert -EPS <= x < u <= tw+EPS and -EPS <= y < v <= th+EPS
                    assert all(separate(cell["box_mm"], other) for other in cells)
                    cells.append(cell["box_mm"])
                    if cell["source"] is not None:
                        pages[book, copy].append(cell["source"])
        if "subset" in plan:
            for face, mark in plan["subset"]["items"][number-1]["marks"].items():
                x, y, u, v = mark["box_mm"]
                if face == "back":
                    if lr:
                        x, u = w-u, w-x
                    else:
                        y, v = h-v, h-y
                assert all(separate((x, y, u, v), box) for box in boxes)
    for stock in plan.get("supplies", []):
        assert stock["consumed"] == consumed[stock["id"]]
        if stock["available"] is not None:
            assert stock["available"] - stock["consumed"] == stock["remaining"] >= 0
    expected = Counter()
    for book, spec in enumerate(job["books"], 1):
        for copy in range(1, spec.get("copies", 1)+1):
            assert sorted(pages[book, copy]) == list(range(1, spec["pages"]+1))
            for n in range(1, plan["books"][book-1]["sheets"]+1):
                expected[book, copy, n] += 1
    assert seen == expected


def regressions(query):
    books = [dict(pages=4, leaf_mm=[105, 148])] * 2
    one = dict(paper="A4", sheets=1)
    for supplies in [{}, dict(stocks=[one]), dict(stocks=[one, dict(paper="A5")])]:
        job = dict(command="gang", books=books, **supplies)
        result = query(job)
        assert result["sheets"] == 1
        geometry(job, result)
    for w, h, cols, rows in [(70, 99, 3, 3), (100, 145, 2, 2), (148, 105, 2, 2)]:
        job = dict(command="gang", books=[dict(pages=2*cols*rows, leaf_mm=[w, h])], stocks=[one])
        geometry(job, query(job))
    # A greedy first placement strands a tile. The bounded retry can fit all eight.
    job = dict(command="gang", stocks=[dict(one, sheets=2)], books=[
        dict(pages=4, leaf_mm=[80, 100]), dict(pages=6, leaf_mm=[130, 70]),
        dict(pages=6, leaf_mm=[120, 160])])
    geometry(job, query(job))

    cal = dict(paper_mm=[210, 297], feed="tray", flip="long")
    for margin, risk in [(8, False), (20, True)]:
        printer = dict(calibrations=[dict(cal, margins_mm=[margin]*4)])
        for detail in ["summary", "all"]:
            result = query(dict(command="plan", pages=8, leaf_mm=[90, 130], printer=printer,
                                detail=detail))
            assert result["calibration"]["edge_risk"] is risk
            codes = [i["code"] for i in result["compatibility"]["items"][0]["issues"]]
            assert ("printable_area" in codes) is risk

    for kind, width in [("insert", 105), ("foldout", 180)]:
        rule = dict(kind=kind, source=3, trim_mm=[width, 148])
        result = query(dict(command="plan", pages=3, specials=[rule], subset=dict(sheet_marks=True)))
        ins = result["inserts"][0]
        box = result["subset"]["items"][-1]["marks"]["front"]["box_mm"]
        l, t, r, b = ins["trim_box_mm"]
        assert separate(box, [l, t, r, b])
        for x in [l, r] + [f["at_mm"] for f in ins["folds"]]:
            for y in (t, b):
                assert separate(box, [x, y-5.5, x, y+5.5], .29)
        for y in (t, b):
            for x in (l, r):
                assert separate(box, [x-5.5, y, x+5.5, y], .29)

    manual = dict(reload="lr", paired=2, inverted=True)
    printer = dict(calibrations=[dict(cal, manual=manual)])
    with tempfile.TemporaryDirectory() as tmp:
        output = Path(tmp) / "manual.zip"
        book = dict(pages=8, leaf_mm=[105, 148], specials=[
            dict(kind="insert", source=3, back=4, trim_mm=[90, 120])])
        query(dict(command="gang", books=[book], printer=printer, output=str(output)))
        with zipfile.ZipFile(output) as z:
            plan = json.loads(z.read("assembly.json"))
            assert z.testzip() is None and plan["inserts"] and plan["stocks"]
            for stock in plan["stocks"] + plan["inserts"]:
                for key in ("front_file", "back_file", "guide_file"):
                    name = stock["calibration"]["manual"][key]
                    assert z.namelist().count(name) == 1 and z.read(name).startswith(b"%PDF")


def randomized(query, rng, count):
    for i in range(count):
        books = []
        for k in range(rng.randint(1, 4)):
            mode = MODES[(i+k) % len(MODES)]
            w = rng.randint(30, 46 if mode == "mini-zine" else 90) + rng.choice([0, .25])
            h = rng.randint(55, 125) + rng.choice([0, .5])
            book = dict(pages=rng.randint(1, 25), copies=rng.randint(1, 2), leaf_mm=[w, h],
                        binding=rng.choice(["left", "right"]), imposition=mode)
            if mode in ("signature", "cut-fold"):
                book.update(batch_size=rng.randint(1, 5), creep=rng.choice(["auto", "off"]))
            books.append(book)
        job = dict(command="gang", books=books, flip=rng.choice(["short", "long"]),
                   edge_mm=rng.choice([0, 2.25, 6]), gap_mm=rng.choice([0, .5, 2]))
        if i % 3:
            job["stocks"] = [dict(paper=rng.choice(["A5", [185, 135], "Letter"]),
                                  sheets=rng.randint(1, 3), thickness_mm=.15, flip="short"),
                             dict(paper="A4", thickness_mm=.09)]
        baseline = query(dict(job, rotate=False))
        geometry(dict(job, rotate=False), baseline)
        result = query(job)
        assert result["sheets"] <= baseline["sheets"]
        sub = query(dict(job, subset=dict(sheet_marks=True, chunk_size=2)))
        geometry(job, sub)
        selection = sub.pop("subset")
        assert sub == result
        assert selection["pdf_pages"] == result["pdf_pages"]
        assert sorted(n for f in selection["files"] for n in f["sheets"]) == list(
            range(1, result["sheets"]+1))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("--seed", type=int, default=3101)
    parser.add_argument("--cases", type=int, default=100)
    args = parser.parse_args()
    if not __debug__ or args.cases < 1:
        parser.error("Use at least one case and enable assertions")
    with subprocess.Popen([args.exe.resolve(), "stdio"], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE) as proc:
        last = None

        def query(job):
            nonlocal last
            last = job
            proc.stdin.write(json.dumps(job).encode() + b"\n")
            proc.stdin.flush()
            reply = json.loads(proc.stdout.readline())
            assert reply["ok"], reply
            return reply["result"]

        try:
            regressions(query)
            randomized(query, random.Random(args.seed), args.cases)
        except Exception:
            print("Failed, seed", args.seed, "last request", json.dumps(last))
            raise
        finally:
            proc.stdin.close()
        assert proc.wait(timeout=10) == 0
    print("Geometry OK, seed", args.seed, "random jobs", args.cases)


if __name__ == "__main__":
    main()
