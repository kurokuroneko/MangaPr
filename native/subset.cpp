// SPDX-License-Identifier: AGPL-3.0-only
#include "core.hpp"

namespace mp {
// Sheet numbers always refer to the complete, calibrated imposition. Bits 0/1
// represent front/back. A blank duplex face still occupies a pass.
J selectSheets(const J &p, const J &options) {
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
    map<pair<string, int>, size_t> groups;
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
            J sources = arr();
            if (insert)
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
        auto group = [&](int pass) {
            auto [it, fresh] =
                groups.emplace(make_pair(original, pass + (paired ? 4 : 0)), files.size());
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
    for (const auto &batch : p.at("batches")) {
        for (const auto &sheet : batch["items"]) {
            const int stock = stockId(batch, sheet);
            add(sheet["sheet"], sheet, stock ? p["stocks"].at(stock - 1) : p, batch["batch"], stock,
                0);
        }
    }
    for (int i = 1; i <= total - body; ++i) {
        const auto &insert = p["inserts"].at(i - 1);
        add(body + i, insert, insert, 0, 0, i);
    }
    for (auto &file : files) {
        auto &ids = file["sheets"];
        if (file.value("reverse", false))
            reverse(ids.begin(), ids.end());
        file["pdf_pages"] = ids.size() * (file["side"] == "both" ? 2 : 1);
    }
    return {{"items", std::move(items)},
            {"sheets", selected},
            {"pdf_pages", faces},
            {"completed", std::move(progress)},
            {"completed_faces", finished},
            {"total_faces", available},
            {"requires_bundle", files.size() > 1},
            {"files", std::move(files)}};
}
} // namespace mp
