// SPDX-License-Identifier: AGPL-3.0-only
#include "core.hpp"

namespace mp {
namespace {
Size portrait(const J &size) { return dimensions(size, "portrait"); }
string label(Size p) { return num(p.w) + " × " + num(p.h) + " mm"; }

void checkRange(const J &printer, string group) {
    auto low = group + "_min_gsm", high = group + "_max_gsm";
    if (printer.contains(low) && printer.contains(high))
        require(printer[low] <= printer[high], low + " exceeds " + high);
}
} // namespace

// Check only assigned physical sheets, after rotation, inheritance and print rules.
// Keep diagnostics independent of page detail so summary and export agree.
J checkPrinter(const J &printer, const J &plan) {
    checkRange(printer, "plain");
    checkRange(printer, "duplex");
    const string tech = str(printer, "technology");
    const Size maximum = printer.contains("max_paper") ? portrait(printer["max_paper"]) : Size{};
    auto sizes = [&](const string &field) {
        set<pair<double, double>> result;
        if (printer.contains(field))
            for (const auto &size : printer[field]) {
                auto p = portrait(size);
                result.emplace(p.w, p.h);
            }
        return result;
    };
    const auto papers = sizes("papers"), duplexPapers = sizes("duplex_papers");
    const J media = printer.value("profiles", arr());
    const J profiles = printer.value("duplex_profiles", arr());
    J items = arr();
    int conflicts = 0, warnings = 0;
    auto check = [&](const J &stock, bool duplex) {
        const auto size = portrait(stock["paper_mm"]);
        const string id = str(stock, "paper_profile");
        const J &grade = schema()["paper_profiles"].at(id);
        const string group = str(grade, "group");
        const auto &gsm = stock["gsm"];
        J issues = arr();
        bool conflict = false;
        auto report = [&](string code, string message, bool error = false) {
            conflict |= error;
            issues.push_back(
                {{"code", code}, {"message", message}, {"severity", error ? "error" : "warning"}});
        };
        if (maximum.w && (size.w > maximum.w || size.h > maximum.h))
            report("paper_too_large", "原纸超出最大幅面 " + label(maximum) + "。", true);
        // Driver lists are often incomplete and may omit custom formats.
        if (!papers.empty() && !papers.contains({size.w, size.h}))
            report("paper_unlisted", "进纸列表未列出此尺寸，请核对自定义纸张设置。");
        if (!media.empty() && find(media.begin(), media.end(), id) == media.end())
            report("profile_unlisted", "进纸列表未列出此纸种，请核对驱动中的介质名称。");
        if (!tech.empty() && grade.contains("technology") &&
            grade["technology"] != (tech == "inkjet" ? "inkjet" : "toner"))
            report("technology_mismatch", "纸张涂层与打印技术不匹配，请换用适配纸张。", true);
        if (str(stock, "mode") == "color" && !printer.value("color", true))
            report("color_unavailable", "已指定彩印，当前设备仅支持黑白。", true);
        if (printer.contains("max_thickness_mm") &&
            stock["thickness_mm"] > printer["max_thickness_mm"])
            report("paper_too_thick",
                   "纸厚 " + num(stock["thickness_mm"]) + " mm 超过 " +
                       num(printer["max_thickness_mm"]) + " mm，请核实单张厚度。",
                   true);
        if (!printer.value("borderless", true) && plan["margin_mm"] == 0)
            report("edge_risk", "设备不支持无边距打印，安全边为零，边缘可能被裁掉。");

        bool unknownWeight = false;
        auto weight = [&](string key, bool lower, bool automatic) {
            if (!printer.contains(key))
                return;
            if (gsm.is_null()) {
                unknownWeight = true;
                return;
            }
            const auto &limit = printer[key];
            if (lower ? gsm < limit : gsm > limit)
                report(automatic ? "duplex_weight" : "paper_weight",
                       num(gsm) +
                           (automatic ? " g/m² 超出自动双面范围，" : " g/m² 超出进纸范围，") +
                           string(lower ? "最低 " : "最高 ") + num(limit) +
                           (automatic && !conflict ? " g/m²。请核对手动翻面条件。" : " g/m²。"),
                       !automatic);
        };
        if (group == "unknown") {
            if (printer.contains("plain_min_gsm") || printer.contains("plain_max_gsm") ||
                printer.contains("special_max_gsm"))
                report("unknown_media", "通用纸未区分普通纸和特殊纸，无法核对进纸克重。");
        } else {
            weight(group + "_min_gsm", true, false);
            weight(group + "_max_gsm", false, false);
        }
        bool manual = stock.contains("calibration") && stock["calibration"].contains("manual");
        if (stock.contains("calibration")) {
            const auto &cal = stock["calibration"];
            if (cal.value("edge_risk", false))
                report("printable_area",
                       "校准后的内容框可能越过可打印区域，请增加安全边或调整套准。");
            if (cal.value("mark_risk", false))
                report("mark_risk", "纸边附近的裁切或折叠标记可能不完整，请按尺寸核对。");
        } else if (printer.contains("calibrations")) {
            report("uncalibrated", "此尺寸、方向、翻边或进纸路径没有匹配的校准记录，使用原版。");
        }
        // Two one-sided passes do not use the automatic duplex path.
        if (!manual && duplex && str(printer, "duplex") == "manual") {
            report("manual_duplex",
                   conflict ? "设备仅支持手动翻面。" : "需要手动翻面，请先用校样确认进纸方向。");
        } else if (!manual && duplex) {
            if (!duplexPapers.empty() && !duplexPapers.contains({size.w, size.h}))
                report("duplex_size", conflict ? "该尺寸不在自动双面列表内。"
                                               : "该尺寸不在自动双面列表内，请核对手动翻面条件。");
            if (!profiles.empty() && find(profiles.begin(), profiles.end(), id) == profiles.end())
                report("duplex_profile",
                       conflict ? "该纸种不在自动双面列表内。"
                                : "该纸种不在自动双面列表内，请确认两面均可印刷后手动翻面。");
            weight("duplex_min_gsm", true, true);
            weight("duplex_max_gsm", false, true);
        }
        if (unknownWeight)
            report("unknown_gsm", "克重未知，无法核对克重限制。");
        if (conflict)
            ++conflicts;
        else if (!issues.empty())
            ++warnings;
        J item = {{"file", str(stock, "file", "body.pdf")},
                  {"kind", str(stock, "kind", "body")},
                  {"paper_mm", stock["paper_mm"]},
                  {"paper_profile", id},
                  {"sides", duplex ? 2 : 1},
                  {"issues", issues},
                  {"status", conflict         ? "error"
                             : issues.empty() ? "ok"
                                              : "warning"}};
        if (stock.contains("front"))
            item["source"] = stock["front"]["source"];
        if (stock.contains("id"))
            item["stock_id"] = stock["id"];
        if (!conflict && group == "special" && printer.value("rear_feed", false))
            item["hint"] = "特殊纸可按说明书尝试后部单张进纸。";
        if (manual) {
            item["hint"] = stock["calibration"]["manual"]["instruction"];
            item["file"] = str(stock["calibration"]["manual"], "front_file") + " / " +
                           str(stock["calibration"]["manual"], "back_file");
        }
        items.push_back(std::move(item));
    };
    if (plan.contains("stocks")) {
        for (const auto &s : plan["stocks"])
            if (integer(s, "sheets"))
                check(s, integer(s, "sides", 2) == 2);
    } else if (integer(plan, "sheets"))
        check(plan, integer(plan, "sides", 2) == 2);
    if (plan.contains("inserts"))
        for (const auto &s : plan["inserts"])
            check(s, integer(s, "sides") == 2);
    return {{"status", conflicts  ? "error"
                       : warnings ? "warning"
                                  : "ok"},
            {"conflicts", conflicts},
            {"warnings", warnings},
            {"items", std::move(items)}};
}
} // namespace mp
