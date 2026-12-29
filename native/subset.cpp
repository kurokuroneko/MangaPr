// SPDX-License-Identifier: AGPL-3.0-only
#include "core.hpp"

namespace mp {
// Keep the PDF and the waste-label exclusion zones on exactly the same ticks.
vector<TrimTick> insertTicks(const J &insert) {
    const auto &box = insert.at("trim_box_mm");
    vector<TrimTick> ticks;
    auto add = [&](bool vertical, double at, bool fold = false) {
        const int axis = vertical ? 1 : 0;
        const double gap = box[axis];
        if (gap < 1)
            return;
        for (int sign : {-1, 1}) {
            double edge = box[axis + (sign < 0 ? 0 : 2)];
            double start = edge + sign * .5, end = edge + sign * min(5.5, gap);
            ticks.push_back(vertical ? TrimTick{at, start, at, end, fold}
                                     : TrimTick{start, at, end, at, fold});
        }
    };
    for (int i : {0, 2}) {
        add(true, box[i]);
        add(false, box[i + 1]);
    }
    for (const auto &fold : insert.at("folds"))
        add(fold["axis"] == "x", fold["at_mm"], true);
    return ticks;
}

namespace {
// Try only strips outside the union of all finished pieces. Never count
// content margins, gutters, blank panels or spaces needed by another book.
J sheetMark(const J &p, const J &sheet, const J &stock, int id, bool back) {
    auto [w, h] = dimensions(stock["paper_mm"]);
    double l = 0, t = 0, r = w, b = h;
    if (stock.contains("trim_box_mm")) {
        auto &a = stock.at("trim_box_mm");
        l = a[0];
        t = a[1];
        r = a[2];
        b = a[3];
    } else if (sheet.contains("pieces")) {
        l = w;
        t = h;
        r = b = 0;
        for (auto &piece : sheet["pieces"]) {
            auto &a = piece.at("box_mm");
            l = min(l, a[0].get<double>());
            t = min(t, a[1].get<double>());
            r = max(r, a[2].get<double>());
            b = max(b, a[3].get<double>());
        }
    } else {
        auto &grid = stock.at("grid");
        l = max(0., (w - grid[1].get<double>() * p["leaf_mm"][0].get<double>()) / 2);
        t = max(0., (h - grid[0].get<double>() * p["leaf_mm"][1].get<double>()) / 2);
        r = w - l;
        b = h - t;
    }
    if (back) {
        if (stock["axis"] == "left-right") {
            double x = w - r;
            r = w - l;
            l = x;
        } else {
            double y = h - b;
            b = h - t;
            t = y;
        }
    }
    J transform = {1, 0, 0, 1, 0, 0}, printable = {0, 0, w, h};
    if (stock.contains("calibration")) {
        const auto &c = stock["calibration"];
        transform = c.at(back ? "back_matrix" : "front_matrix");
        if (c.contains("printable_mm"))
            printable = c["printable_mm"];
    }
    auto fits = [&](double x, double y) {
        double X = transform[0].get<double>() * x + transform[2].get<double>() * y +
                   transform[4].get<double>();
        double Y = transform[1].get<double>() * x + transform[3].get<double>() * y +
                   transform[5].get<double>();
        return X >= printable[0].get<double>() + .25 && X <= printable[2].get<double>() - .25 &&
               Y >= printable[1].get<double>() + .25 && Y <= printable[3].get<double>() - .25;
    };
    // Place near the trim, away from the printer's unprintable outside edge.
    constexpr double length = 47, height = 3.6, inset = .7;
    vector<TrimTick> ticks;
    if (!back && stock.contains("trim_box_mm"))
        ticks = insertTicks(stock);
    // Stay clear of long guillotine lines and the spine when a better
    // position exists. Prefer an inset that also works on uncalibrated devices.
    for (double outer : {4., .25})
        for (int edge : {0, 1, 2, 3})
            for (double fraction : {.25, .75, .5, .125, .875}) {
                bool vertical = edge >= 2;
                double width = vertical ? height : length, high = vertical ? length : height;
                double x = edge == 2   ? l - inset - width
                           : edge == 3 ? r + inset
                                       : w * fraction - width / 2;
                double y = edge == 0   ? t - inset - high
                           : edge == 1 ? b + inset
                                       : h * fraction - high / 2;
                if (!fits(x, y) || !fits(x + width, y) || !fits(x, y + high) ||
                    !fits(x + width, y + high) || x < outer || y < outer || x + width > w - outer ||
                    y + high > h - outer)
                    continue;
                bool crossing = false;
                auto intersects = [&](double a, double b, double c, double d) {
                    constexpr double clearance = .3;
                    return min(a, c) <= x + width + clearance && max(a, c) >= x - clearance &&
                           min(b, d) <= y + high + clearance && max(b, d) >= y - clearance;
                };
                for (const auto &tick : ticks)
                    crossing |= intersects(tick.x, tick.y, tick.u, tick.v);
                if (!back && stock.contains("guides_mm"))
                    for (const auto &guide : stock["guides_mm"]) {
                        const auto &a = guide.at("segment");
                        crossing |= intersects(a[0], a[1], a[2], a[3]);
                    }
                if (!back && stock.contains("cuts_mm")) {
                    for (double u : stock["cuts_mm"]["x"])
                        crossing |= x <= u && u <= x + width;
                    for (double v : stock["cuts_mm"]["y"])
                        crossing |= y <= v && v <= y + high;
                    if (stock.contains("fold_mm") && stock["fold_mm"].is_number()) {
                        double u = stock["fold_mm"];
                        crossing |= x <= u && u <= x + width;
                    }
                }
                if (!back && sheet.contains("pieces"))
                    for (const auto &cut : sheet["cuts_mm"])
                        crossing |= intersects(cut[0], cut[1], cut[2], cut[3]);
                if (crossing)
                    continue;
                ostringstream label;
                label << "MP-" << setfill('0') << setw(4) << id << (back ? " BACK" : " FRONT")
                      << "  " << round(w) << "x" << round(h) << "  TOP";
                return {{"text", label.str()},
                        {"box_mm", {x, y, x + width, y + high}},
                        {"vertical", vertical}};
            }
    return nullptr;
}

J recover(const J &p, const J &options) {
    require(!options.contains("mark"), "cannot combine recovery and mark");
    const auto &op = options.at("recovery");
    J initial = options;
    initial.erase("recovery");
    initial["sheet_marks"] = false;
    auto before = selectSheets(p, initial);
    int index = op["file"], last = op["last_good"];
    require(index <= int(before["files"].size()), "invalid recovery file");
    const auto &file = before["files"][index - 1];
    const auto &ids = file["sheets"];
    auto end = find(ids.begin(), ids.end(), last);
    require(!last || end != ids.end(), "last_good must be a global sheet in this file");
    const bool fronts = op.value("fronts_ready", false);
    require(!fronts || file["side"] == "back", "fronts_ready requires a back pass");
    set<int> scope;
    for (int id : ids)
        scope.insert(id);
    IDs damaged;
    if (op.contains("damaged"))
        damaged = positions(op["damaged"], before["items"].size());
    for (int id : damaged)
        require(scope.contains(id) && id != last,
                "damaged must belong to this file and cannot include last_good");
    J confirmed = arr();
    if (last)
        for (auto it = ids.begin(); it != end + 1; ++it)
            confirmed.push_back(*it);
    J progress = J::object();
    for (string side : {"front", "back"}) {
        set<int> done;
        for (int id : before["completed"][side])
            done.insert(id);
        if (op.value("prior_files", false))
            for (int f = 0; f < index - 1; ++f) {
                const auto &previous = before["files"][f];
                if (previous["side"] == side || previous["side"] == "both")
                    for (int id : previous["sheets"])
                        done.insert(id);
            }
        if (fronts && side == "front")
            done.insert(scope.begin(), scope.end());
        if (file["side"] == side || file["side"] == "both")
            for (int id : confirmed)
                done.insert(id);
        for (int id : damaged)
            done.erase(id);
        progress[side] = done;
    }
    J next = {{"completed", progress}, {"side", "both"}, {"remaining", true}};
    for (auto key : {"chunk_size", "sheet_marks"})
        if (options.contains(key))
            next[key] = options[key];
    auto result = selectSheets(p, next);
    result["recovery"] = {{"file", file["file"]}, {"confirmed", confirmed}, {"damaged", damaged}};
    return result;
}
} // namespace
// Sheet numbers always refer to the complete, calibrated imposition. Bits 0/1
// represent front/back. A blank duplex face still occupies a pass.
J selectSheets(const J &p, const J &options) {
    if (options.contains("recovery"))
        return recover(p, options);
    const bool gang = p.contains("books"), marks = options.value("sheet_marks", false);
    const int limit = integer(options, "chunk_size");
    int marked = 0;
    const int body = p["sheets"], total = integer(p, "total_sheets", body);
    const string side = str(options, "side"), mark = str(options, "mark");
    const int mask = side == "front" ? 1 : side == "back" ? 2 : 3;
    const bool remaining = options["remaining"];
    vector<int> done(total + 1), wanted(total + 1, mask);
    if (options.contains("sheets")) {
        fill(wanted.begin(), wanted.end(), 0);
        for (int id : positions(options.at("sheets"), total))
            wanted[id] = mask;
    }
    if (options.contains("completed")) {
        for (auto key : {"front", "back"})
            for (int id : positions(options["completed"][key], total))
                done[id] |= string(key) == "front" ? 1 : 2;
    }
    J items = arr(), files = arr(), progress = {{"front", arr()}, {"back", arr()}};
    map<tuple<string, int, int>, size_t> groups;
    map<pair<string, int>, int> counts;
    int selected = 0, faces = 0, finished = 0, available = 0;
    auto name = [](int m) { return m == 3 ? "both" : m == 2 ? "back" : m == 1 ? "front" : "none"; };
    auto add = [&](int id, const J &sheet, const J &stock, int batch, int stockId, int insert) {
        const int valid = integer(stock, "sides", 2) == 1 ? 1 : 3;
        require(!(done[id] & ~valid), "single-sided sheet has no completed back: " + to_string(id));
        int pick = wanted[id] & valid;
        if (remaining)
            pick &= ~done[id];
        if (mark == "printed")
            done[id] |= pick;
        if (mark == "pending")
            done[id] &= ~pick;
        const string original = str(stock, "file", "body.pdf");
        J item = {{"sheet", id},
                  {"file", original},
                  {"file_sheet", integer(sheet, "file_sheet", insert ? 1 : id)},
                  {"kind", insert ? str(stock, "kind") : "body"},
                  {"batch", batch},
                  {"requested", wanted[id] != 0},
                  {"selected", name(pick)},
                  {"completed", name(done[id])}};
        if (insert && sheet.contains("copy"))
            item["copy"] = sheet["copy"];
        if (gang)
            item["stock_id"] = stockId;
        if (marks)
            item["marks"] = J::object();
        if (gang && insert)
            item["book"] = sheet["book"];
        if (gang && !insert) {
            item["pieces"] = arr();
            for (auto &part : sheet["pieces"]) {
                J record = J::object();
                for (auto key : {"book", "copy", "book_sheet", "batch"})
                    record[key] = part[key];
                for (auto face : {"front", "back"}) {
                    record[face] = arr();
                    for (auto &cell : part[face])
                        record[face].push_back(cell["source"]);
                }
                item["pieces"].push_back(std::move(record));
            }
        }
        for (int bit : {1, 2}) {
            if (!(valid & bit))
                continue;
            ++available;
            const string key = name(bit);
            if (done[id] & bit) {
                progress[key].push_back(id);
                ++finished;
            }
            if (pick & bit)
                ++faces;
            if (marks && (pick & bit)) {
                auto placement = sheetMark(p, sheet, stock, id, bit == 2);
                if (!placement.is_null()) {
                    ++marked;
                    item["marks"][key] = std::move(placement);
                }
            }
            J sources = arr();
            if (gang && !insert) {
                for (auto &part : item["pieces"])
                    for (auto &src : part[key])
                        sources.push_back(src);
            } else if (insert)
                sources.push_back(sheet[key]["source"]);
            else
                for (const auto &cell : sheet[key])
                    sources.push_back(cell["source"]);
            item[key] = std::move(sources);
        }
        items.push_back(std::move(item));
        if (!pick)
            return;
        ++selected;
        const bool manual =
            stock.contains("calibration") && stock["calibration"].contains("manual");
        // Keep the fresh two-pass stack separate from partially printed sheets.
        const bool paired = manual && pick == 3;
        const int chunk = limit ? counts[{original, pick}]++ / limit + 1 : 0;
        auto group = [&](int pass) {
            auto [it, fresh] =
                groups.emplace(make_tuple(original, pass + (paired ? 4 : 0), chunk), files.size());
            if (fresh) {
                const string label = paired ? (pass == 1 ? "01-front" : "02-back") : name(pass);
                J file = {{"file", original.substr(0, original.size() - 4) + "-" + label + ".pdf"},
                          {"side", name(pass)},
                          {"sheets", arr()},
                          {"stock_id", stockId},
                          {"insert", insert},
                          {"paper_mm", stock["paper_mm"]},
                          {"paper_profile", stock["paper_profile"]},
                          {"mode", str(stock, "mode", "default")},
                          {"flip", pass == 3 ? str(stock, "flip") : "simplex"}};
                if (limit) {
                    file["chunk"] = chunk;
                    ostringstream prefix;
                    prefix << original.substr(0, original.size() - 4) << "-part-" << setfill('0')
                           << setw(3) << chunk << "-" << label << ".pdf";
                    file["file"] = prefix.str();
                }
                if (gang || marks || limit)
                    for (auto key : {"supply_id", "gsm", "thickness_mm", "media"})
                        if (stock.contains(key))
                            file[key] = stock[key];
                if (manual) {
                    const auto &m = stock["calibration"]["manual"];
                    file["paired"] = paired;
                    file["reverse"] = pass == 2 && m["reverse"] == true;
                    if (paired)
                        file["instruction"] = pass == 1
                                                  ? "另取新纸，印完保留整叠供配套背面文件使用。"
                                                  : str(m, "instruction");
                    else if (pass == 1)
                        file["instruction"] = "仅印正面，核对纸张顺序及进纸方向。";
                    else
                        file["instruction"] =
                            "仅补背面。按原正面出纸的方向和叠放顺序整理所选纸张，" +
                            reloadText(str(m, "reload")) +
                            "后放回原纸槽。文件已按校准结果处理，无需再倒序或旋转。";
                }
                files.push_back(std::move(file));
            }
            files[it->second]["sheets"].push_back(id);
        };
        if (paired) {
            group(1);
            group(2);
        } else
            group(pick);
    };
    if (gang) {
        for (const auto &sheet : p["items"]) {
            int stock = sheet["stock_id"];
            add(sheet["sheet"], sheet, p["stocks"].at(stock - 1), 0, stock, 0);
        }
    } else
        for (const auto &batch : p.at("batches")) {
            for (const auto &sheet : batch["items"]) {
                const int stock = stockId(batch, sheet);
                add(sheet["sheet"], sheet, stock ? p["stocks"].at(stock - 1) : p, batch["batch"],
                    stock, 0);
            }
        }
    for (int i = 1; i <= total - body; ++i) {
        const auto &insert = p["inserts"].at(i - 1);
        add(body + i, insert, insert, 0, 0, i);
    }
    for (auto &file : files) {
        auto &ids = file["sheets"];
        if (limit) {
            const int insert = file["insert"], stock = file["stock_id"];
            const auto &s = insert  ? p["inserts"].at(insert - 1)
                            : stock ? p["stocks"].at(stock - 1)
                                    : p;
            int pick = file.value("paired", false) || file["side"] == "both" ? 3
                       : file["side"] == "back"                              ? 2
                                                                             : 1;
            file["chunks"] = ceilDiv(counts.at({str(s, "file", "body.pdf"), pick}), limit);
        }
        if (file.value("reverse", false))
            reverse(ids.begin(), ids.end());
        file["pdf_pages"] = ids.size() * (file["side"] == "both" ? 2 : 1);
    }
    J result = {{"items", std::move(items)},
                {"sheets", selected},
                {"pdf_pages", faces},
                {"completed", std::move(progress)},
                {"completed_faces", finished},
                {"total_faces", available},
                {"requires_bundle", files.size() > 1},
                {"files", std::move(files)}};
    if (marks)
        result["marked_faces"] = marked;
    return result;
}
} // namespace mp
