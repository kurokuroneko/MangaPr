// SPDX-License-Identifier: AGPL-3.0-only
#include "core.hpp"
#include <numbers>

namespace mp {
namespace {
double rounded(double v) { return round(v * 1000000) / 1000000; }
// Affine [a,b,c,d,e,f] in mm, origin at top left, positive y down.
J transform(Size s, double scale, double angle, double dx, double dy) {
    const double a = cos(angle) * scale, b = sin(angle) * scale;
    const double x = s.w / 2 + dx, y = s.h / 2 + dy;
    return {a, b, -b, a, s.w / 2 - a * x + b * y, s.h / 2 - b * x - a * y};
}
pair<double, double> point(const J &m, double x, double y) {
    return {m[0].get<double>() * x + m[2].get<double>() * y + m[4].get<double>(),
            m[1].get<double>() * x + m[3].get<double>() * y + m[5].get<double>()};
}
string key(const J &entry) {
    return str(entry, "feed") + ":" + str(entry, "flip") + ":" + num(entry["paper_mm"][0]) + "x" +
           num(entry["paper_mm"][1]);
}
} // namespace
string reloadText(const string &reload) {
    if (reload == "lr")
        return "整叠左右翻面";
    if (reload == "tb")
        return "整叠上下翻面";
    if (reload == "rotate")
        return "整叠在桌面上旋转 180°，不翻面";
    return "整叠保持原方向，不翻面";
}

J calibrate(const J &entry) {
    auto s = dimensions(entry["paper_mm"]);
    const double w = s.w, h = s.h;
    const double ref = w >= 130 ? 100 : w >= 75 ? 50 : 20;
    const bool lr = (w <= h) == (entry["flip"] == "long");
    J result = {{"entry", entry},
                {"key", key(entry)},
                {"reference_mm", ref},
                {"turn", lr ? "左右翻面" : "上下翻面"}};
    if (entry.contains("manual")) {
        const auto &test = entry["manual"];
        bool reverse = test["paired"] == 2, rotate = test["inverted"];
        result["manual"] = {
            {"reverse", reverse},
            {"rotate", rotate},
            {"reload", test["reload"]},
            {"instruction",
             "先单面顺序打印正面。面对出纸盘，" + reloadText(str(test, "reload")) +
                 "，按校准时的方向放回原纸槽。再单面顺序打印背面，不跳过空白页。背面文件已" +
                 (reverse ? "倒序" : "按正序排列") + (rotate ? "并旋转 180°。" : "。")}};
    }
    if (entry.contains("margins_mm")) {
        auto &m = entry["margins_mm"];
        require(m.size() == 4, "expected four calibration margins");
        double l = m.at(0), t = m.at(1), r = w - m.at(2).get<double>(),
               b = h - m.at(3).get<double>();
        require(l < r && t < b, "calibration margins leave no printable area");
        result["printable_mm"] = {l, t, rounded(r), rounded(b)};
        result["area_mm"] = {rounded(r - l), rounded(b - t)};
        result["printable_percent"] = {100 * l / w, 100 * t / h, 100 * r / w, 100 * b / h};
    }
    const J reg = entry.value("registration", J::object());
    double dx = reg.value("dx_mm", 0.), dy = reg.value("dy_mm", 0.);
    double theta = reg.value("angle_deg", 0.) * numbers::pi / 180.;
    double front = ref / reg.value("front_mm", ref), back = ref / reg.value("back_mm", ref);
    require(front >= .8 && front <= 1.25 && back >= .8 && back <= 1.25,
            "calibration reference length out of range");
    require(abs(dx) < w / 3 && abs(dy) < h / 3, "calibration offset too large");
    result["front_matrix"] = transform(s, front, 0, 0, 0);
    result["back_aligned"] = transform(s, back, -theta, dx, dy);
    bool invert = result.contains("manual") && result["manual"]["rotate"] == true;
    result["back_matrix"] = transform(s, invert ? -back : back, -theta, dx, dy);
    result["scale_percent"] = {rounded(front * 100), rounded(back * 100)};
    const auto [tx, ty] = point(result["back_aligned"], w / 2, h / 2);
    result["correction_mm"] = {rounded(tx - w / 2), rounded(ty - h / 2)};
    result["angle_deg"] = rounded(-reg.value("angle_deg", 0.));
    // Target offsets viewed through the back. Preview coordinates are millimetres
    // of error, magnified by the viewer, not PDF coordinates.
    J targets = arr(), residual = arr();
    for (double x : {-ref / 2, 0., ref / 2}) {
        targets.push_back({rounded(dx + x * (cos(theta) / back - 1 / front)),
                           rounded(dy + x * sin(theta) / back)});
        // Simulate the measured printer error on each corrected test cross.
        const auto [u, v] = point(result["back_matrix"], w / 2 + x, h / 2);
        const auto [f, g] = point(result["front_matrix"], w / 2 + x, h / 2);
        const double bx = (u - w / 2) / (invert ? -back : back),
                     by = (v - h / 2) / (invert ? -back : back);
        residual.push_back({rounded(dx + cos(theta) * bx - sin(theta) * by - (f - w / 2) / front),
                            rounded(dy + sin(theta) * bx + cos(theta) * by - (g - h / 2) / front)});
    }
    result["errors_mm"] = targets;
    result["residual_mm"] = residual;
    return result;
}

void applyCalibrations(const J &printer, J &plan) {
    if (!printer.contains("calibrations"))
        return;
    const auto feed = str(printer, "feed", "tray");
    map<string, J> byKey;
    for (const auto &entry : printer["calibrations"]) {
        auto info = calibrate(entry);
        require(byKey.emplace(key(entry), info).second, "duplicate calibration");
    }
    auto apply = [&](J &stock, bool duplex, int sheets) {
        if (!sheets)
            return;
        string flip = str(stock, "flip", "long");
        J match = {{"paper_mm", stock["paper_mm"]}, {"feed", feed}, {"flip", flip}};
        auto it = byKey.find(key(match));
        if (it == byKey.end() && !duplex) {
            match["flip"] = flip == "long" ? "short" : "long";
            it = byKey.find(key(match));
        }
        if (it == byKey.end())
            return;
        J info = it->second;
        if (!duplex)
            info.erase("manual");
        if (info.contains("manual")) {
            auto &manual = info["manual"];
            string base = str(stock, "file", "body.pdf");
            base.resize(base.size() - 4);
            manual["front_file"] = base + "-01-front.pdf";
            manual["back_file"] = base + "-02-back.pdf";
            manual["guide_file"] = base + "-03-guide.pdf";
            plan["manual_bundle"] = true;
            plan["requires_bundle"] = true;
        }
        auto s = dimensions(stock["paper_mm"]);
        if (info.contains("printable_mm") || info["entry"].contains("registration")) {
            auto area = info.value("printable_mm", J{0., 0., s.w, s.h});
            double left = 0, top = 0;
            if (stock.contains("offset_mm")) {
                left = stock["offset_mm"][0];
                top = stock["offset_mm"][1];
            } else if (stock.contains("trim_box_mm")) {
                left = stock["trim_box_mm"][0];
                top = stock["trim_box_mm"][1];
            } else if (stock.contains("grid") && plan.contains("leaf_mm")) {
                // A single cut-stack grid can be smaller than its parent sheet.
                auto leaf = dimensions(plan["leaf_mm"]);
                left = max(0., (s.w - stock["grid"][1].get<int>() * leaf.w) / 2);
                top = max(0., (s.h - stock["grid"][0].get<int>() * leaf.h) / 2);
            }
            double margin = plan["margin_mm"];
            bool risk = false;
            for (int face = 0; face < (duplex ? 2 : 1); ++face) {
                const auto &matrix = info[face ? "back_matrix" : "front_matrix"];
                for (double x : {left + margin, s.w - left - margin})
                    for (double y : {top + margin, s.h - top - margin}) {
                        auto [u, v] = point(matrix, x, y);
                        risk |=
                            u + 1e-6 < area[0].get<double>() || v + 1e-6 < area[1].get<double>() ||
                            u - 1e-6 > area[2].get<double>() || v - 1e-6 > area[3].get<double>();
                    }
            }
            info["edge_risk"] = risk;
            info["mark_risk"] = (plan.contains("books") || stock.contains("guides_mm") || stock.contains("fold_mm") ||
                                 stock.contains("trim_box_mm") || !stock["cuts_mm"]["x"].empty() ||
                                 !stock["cuts_mm"]["y"].empty()) &&
                                (area[0] > 0 || area[1] > 0 || area[2] < s.w || area[3] < s.h);
        }
        stock["calibration"] = std::move(info);
    };
    if (plan.contains("stocks")) {
        for (auto &stock : plan["stocks"])
            apply(stock, integer(stock, "sides", 2) == 2, integer(stock, "sheets"));
    } else
        apply(plan, integer(plan, "sides", 2) == 2, integer(plan, "sheets"));
    if (plan.contains("inserts"))
        for (auto &insert : plan["inserts"])
            apply(insert, integer(insert, "sides") == 2, 1);
    if (plan.contains("batches") && plan.value("manual_bundle", false)) {
        for (auto &batch : plan["batches"]) {
            for (auto &sheet : batch["items"]) {
                const auto id = stockId(batch, sheet);
                const auto &stock = id ? plan["stocks"].at(id - 1) : plan;
                if (!stock.contains("calibration") || !stock.at("calibration").contains("manual"))
                    continue;
                const bool reverse = stock.at("calibration").at("manual").at("reverse");
                int n = integer(sheet, "file_sheet", integer(sheet, "sheet"));
                sheet["pass_pages"] = {n, reverse ? integer(stock, "sheets") + 1 - n : n};
            }
        }
    }
}
} // namespace mp
