// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "core.hpp"

namespace mp {
struct FoldPage {
    int number;
    bool inverted;
};
// x,y always identify a physical panel as seen from the front. Duplex mirroring
// and printer rotation are applied once, by the caller, after this mapping.
inline FoldPage foldedPage(const string &mode, bool right, int x, int y, int face, int sheet,
                           int sheets) {
    if (mode == "mini-zine") {
        constexpr int ring[2][4] = {{5, 4, 3, 2}, {6, 7, 8, 1}};
        return {ring[y][right ? 3 - x : x], y == 0};
    }
    if (right)
        x = 1 - x;
    if (mode == "quarto") {
        // The upper row turns behind the lower one, exposing its verso on the inside.
        constexpr int cross[2][2][2] = {{{5, 6}, {4, 3}}, {{8, 7}, {1, 2}}};
        return {cross[y][x][face], y == 0};
    }
    const int strips = mode == "cut-fold" ? 2 : 1;
    const int depth = 2 * (strips * sheet + y) + face;
    return {x ? 1 + depth : 4 * strips * sheets - depth, false};
}

// Coordinates are mm, origin at the flat sheet centre, +y down and +z toward
// the reader. Each rigid panel rotates around its own centre: Ry * Rx.
// The trajectory is shared by all sheets, including a partially filled last one.
inline void foldingProgram(J &plan, const string &mode, bool right, bool vertical, Size leaf,
                           bool animate) {
    const bool mini = mode == "mini-zine", cross = mode == "quarto", cut = mode == "cut-fold";
    const int rows = mode == "signature" ? 1 : 2, cols = mini ? 4 : 2;
    const double w = leaf.w, h = leaf.h, dir = right ? -1. : 1., pi = acos(-1.);
    const double width = plan["paper_mm"][0], height = plan["paper_mm"][1];
    const double mx = width / 2, my = height / 2;
    const double left = max(0., mx - cols * w / 2), top = max(0., my - rows * h / 2);
    const double rightEdge = width - left, bottom = height - top;
    auto &marks = plan["guides_mm"] = arr();
    auto mark = [&](string kind, double x1, double y1, double x2, double y2) {
        marks.push_back({{"kind", kind}, {"segment", {x1, y1, x2, y2}}});
    };
    if (mini || cross)
        mark("fold", left, my, rightEdge, my);
    for (int x = 1; x < cols; ++x)
        mark("fold", mx + (x - cols / 2) * w, top, mx + (x - cols / 2) * w, bottom);
    if (cut)
        mark("cut", left, my, rightEdge, my);
    if (mini)
        mark("slit", mx - w, my, mx + w, my);
    auto &steps = plan["fold_steps"] = arr();
    auto step = [&](string action, string title, string hint) {
        steps.push_back({{"action", action}, {"title", title}, {"instruction", hint}});
    };
    step("flat", "检查印张",
         mini ? "只印正面。倒置的上排会在折叠后转正。"
              : "按所选翻边双面打印，正面朝上。保留空白面。");
    if (left > 1e-8 || top > 1e-8)
        steps[0]["instruction"] = str(steps[0], "instruction") + "先按外裁线裁去余边，再折叠。";
    if (mini) {
        step("crease", "预折八格", "沿三条竖线和横向中线分别压出折痕，再完全展开。");
        step("slit", "开中缝", "沿横向中线只切中间两格，左右两端保持相连。");
        step("fold", "长边对折", "上半张向背后折，让印刷面朝外，切口在上。");
        step("squeeze", "推开切口", "把左右两端向中间推，切口两侧向前后张开，俯视呈十字。");
        step("wrap", "收拢成册", "固定封面一翼，依页序将其余三翼从背后绕拢。每张独立成册。");
    } else {
        if (cut) {
            step("cut", "横裁一刀", "沿横向中线裁开，勿裁竖向书脊。");
            step("stack", "上下配对", "保持正面朝上，将下半张移到上半张下方，页顶对齐。");
        }
        if (cross)
            step("fold", "横向对折", "上半张向背后折，倒置的一排转到背后，封闭折边在上。");
        step("fold", "合拢书脊",
             right ? "将右侧向背后折，书脊在右。" : "将左侧向背后折，书脊在左。");
        if (cross)
            step("open", "裁开封边", "沿折好后的上侧封闭边裁开，保留竖向书脊。每张独立成帖。");
        else
            step("nest", "按序套帖",
                 cut ? "每张的上半包住下半，再按纸号由外向内嵌套。各帖按序叠放。"
                     : "第 1 张在最外，按印张顺序向内套。各帖按序叠放。");
    }
    const int spine = cut ? 3 : cross ? 2 : 1;
    if (cut || cross)
        steps[1]["line_mm"] = {left, my, rightEdge, my};
    if (mini) {
        steps[2]["line_mm"] = {mx - w, my, mx + w, my};
        steps[3]["line_mm"] = {left, my, rightEdge, my};
    } else {
        steps[spine]["line_mm"] = {mx, cross ? my : top, mx, cut ? my : bottom};
        if (cross) {
            steps.back()["line_mm"] = {right ? left : mx, my, right ? mx : rightEdge, my};
            steps.back()["edge"] = "top";
        }
    }
    if (!animate)
        return;
    auto &model = plan["animation"];
    // Exaggerate layer gaps for readability, keeping the physical estimate separate.
    constexpr double scale = 5;
    const double pitch = plan.at("thickness_mm").get<double>() * scale;
    model["thickness_scale"] = scale;
    model["panel_mm"] = leaf.json();
    model["pose_fields"] = {"x_mm", "y_mm", "z_mm", "rotate_x_deg", "rotate_y_deg"};
    model["camera_fields"] = {"pitch_deg", "yaw_deg", "target_x_mm", "target_y_mm", "zoom"};
    model["panels"] = arr();
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < cols; x++) {
            int back = vertical ? y * cols + cols - 1 - x : (rows - 1 - y) * cols + x;
            model["panels"].push_back({{"front", y * cols + x},
                                       {"back", mini ? J(nullptr) : J(back)},
                                       {"back_turn", vertical ? 0 : 180}});
        }
    // Sample actual hinges in the CLI, so clients only interpolate poses.
    auto round4 = [](double a) { return round(a * 10000.) / 10000.; };
    for (int i = 0; i < int(steps.size()); i++) {
        auto &s = steps[i];
        auto &frames = s["frames"] = arr();
        const string action = s["action"];
        const int samples = i == 0 ? 0 : action == "wrap" ? 60 : 24;
        for (int frame = 0; frame <= samples; frame++) {
            double t = samples ? double(frame) / samples : 0;
            auto progress = [&](int index) { return i > index ? 1. : i == index ? t : 0.; };
            double a = mini ? progress(3) : cross ? progress(1) : 0;
            double b = mini ? progress(4) : progress(spine);
            double wrap = mini ? progress(5) : 0;
            double stack = cut ? progress(2) : 0;
            double gap = cut ? max(0., progress(1) * 2 - 1) * (1 - stack) * .10 * h : 0;
            double crease = action == "crease" ? sin(pi * t) * 35 : 0;
            J panels = arr();
            for (int y = 0; y < rows; y++)
                for (int k = 0; k < cols; k++) {
                    int x = right ? cols - 1 - k : k;
                    double px = (x - (cols - 1) / 2.) * w, py = (y - (rows - 1) / 2.) * h, pz = 0,
                           rx = 0, ry = 0;
                    if (y == 0 && (mini || cross)) {
                        rx = 180 * a;
                        py = -h / 2 * cos(a * pi);
                        pz = -h / 2 * sin(a * pi) - pitch * a * (1 - wrap);
                    }
                    if (cut) {
                        py += y ? gap - stack * h : 0;
                        if (y)
                            pz = -pitch * stack;
                    }
                    if (crease > 1e-5) {
                        // Alternating mountain and valley creases, then flatten for the slit.
                        ry = (x % 2 ? -1 : 1) * crease;
                        px *= cos(crease * pi / 180);
                    } else if (mini) {
                        // Centre slit forms two independent two-panel chains. Outer
                        // panels stay paired. Collapse the resulting four rays in order.
                        int ray = (x == 0 ? 2 : x == 3 ? 0 : y == 0 ? 1 : 3);
                        double angle = pi * b / 2, sign = x < 2 ? -1. : 1.;
                        bool middle = x == 1 || x == 2;
                        px = sign * w * (middle ? .5 * cos(angle) : .5 + cos(angle));
                        if (middle) {
                            ry = (y ? 1. : -1.) * sign * 90 * b;
                            // Keep the two sides of each raised wing on opposite
                            // sides of its mid-plane when the slit closes.
                            px += sign * .5 * pitch * sin(angle) * (1 - wrap);
                            pz += (y ? 1. : -1.) * w * .5 * sin(angle);
                        }
                        double turn = -90 * min(double(ray), 3 * wrap);
                        double r = turn * pi / 180;
                        double nx = px * cos(r) + pz * sin(r);
                        pz = -px * sin(r) + pz * cos(r);
                        px = nx;
                        ry += turn;
                        // Separate coincident layers by an illustrative paper thickness.
                        if (wrap > 0) {
                            int page = foldedPage(mode, false, x, y, 0, 0, 1).number;
                            pz += wrap * (1 - page) * pitch;
                        }
                    } else if (x == 0) {
                        ry = -180 * b;
                        double r = ry * pi / 180;
                        double nx = px * cos(r) + pz * sin(r);
                        pz = -px * sin(r) + pz * cos(r) - (cross || cut ? 3 : 1) * pitch * b;
                        px = nx;
                    }
                    panels.push_back(
                        {round4(px * dir), round4(py), round4(pz), round4(rx), round4(ry * dir)});
                }
            // Track the centre of the folded area. Every client uses the same framing.
            const double close = mini ? wrap : b;
            const double focusY = cut ? -stack : a;
            frames.push_back({{"panels", std::move(panels)},
                              {"camera",
                               {round4(-12. - (mini ? 33 * b * (1 - wrap) : 0)),
                                round4(dir * (15. + (mini ? 17 * b * (1 - wrap) : 0))),
                                round4(w * .5 * dir * close), round4(h * .5 * focusY),
                                round4(1. + (mini ? .53 : .34) * close)}}});
        }
    }
}
} // namespace mp
