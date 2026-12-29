// SPDX-License-Identifier: AGPL-3.0-only
#include "core.hpp"
#include "folding.hpp"
#include <charconv>

namespace mp {
IDs positions(const J &input, int n) {
    set<int> chosen;
    auto add = [&](int p) {
        require(p >= 1 && p <= n, "positions must be within 1.." + to_string(n));
        require(chosen.insert(p).second, "repeated position " + to_string(p));
    };
    if (input.is_array()) {
        for (auto &p : input)
            add(p);
    } else {
        string s = input;
        for (auto [from, to] : {pair<string, string>{"，", ","}, {"–", "-"}}) {
            size_t k = 0;
            while ((k = s.find(from, k)) != string::npos)
                s.replace(k++, from.size(), to);
        }
        istringstream in(s);
        int a, b;
        do {
            require(bool(in >> a), "expected positions such as 2,5-7");
            b = a;
            in >> ws;
            if (in.peek() == '-') {
                in.get();
                require(bool(in >> b), "expected range end");
            }
            require(1 <= a && a <= b && b <= n, "positions must be within 1.." + to_string(n));
            for (int x = a; x <= b; x++)
                add(x);
            in >> ws;
            if (in.peek() == EOF)
                break;
            require(in.get() == ',', "invalid separator");
        } while (true);
    }
    return {chosen.begin(), chosen.end()};
}
J reorder(const J &j, int n) {
    require(n > 0, "provide the page count or a matching full order");
    IDs seq(n), selected;
    iota(seq.begin(), seq.end(), 1);
    if (j.contains("order") && j["order"].is_array()) {
        IDs ids = j["order"];
        auto sorted = ids;
        sort(sorted.begin(), sorted.end());
        require(sorted == seq, "order must contain each source page 1..N exactly once");
        seq.swap(ids);
    }
    for (const auto &m : j.at("moves")) {
        IDs ids = positions(m["pages"], n), group, rest;
        int to = m["to"];
        require(to + int(ids.size()) - 1 <= n, "move.to outside book");
        vector<bool> marked(n);
        for (int i : ids)
            marked[i - 1] = true;
        for (int i = 0; i < n; ++i)
            (marked[i] ? group : rest).push_back(seq[i]);
        rest.insert(rest.begin() + to - 1, group.begin(), group.end());
        seq.swap(rest);
        selected.resize(ids.size());
        iota(selected.begin(), selected.end(), to);
    }
    return {{"order", seq}, {"selection", selected}};
}
static Size pairSize(const J &p) { return {p.at(0), p.at(1)}; }
Size dimensions(J paper, string dir) {
    if (paper.is_string()) {
        auto name = lower(paper.get<string>());
        for (auto &[key, size] : schema()["papers_mm"].items())
            if (lower(key) == name) {
                paper = size;
                break;
            }
    }
    require(paper.is_array(), "unknown paper, see schema for supported sizes");
    Size p = pairSize(paper);
    if (!dir.empty() && ((p.w > p.h) != (dir == "landscape")))
        swap(p.w, p.h);
    return p;
}
// Paper type is independent of cut size. A new type starts with its nominal
// defaults. Overrides without a type inherit the other fields from the job.
J paperSettings(const J &spec, const J &parent) {
    auto id = str(spec, "paper_profile");
    J result = parent;
    if (!id.empty() || parent.is_null()) {
        if (id.empty())
            id = schema().at("default_paper_profile");
        const auto &type = schema().at("paper_profiles").at(id);
        result = {
            {"paper_profile", id}, {"gsm", type["gsm"]}, {"thickness_mm", type["thickness_mm"]}};
    }
    if (spec.contains("gsm"))
        result["gsm"] = spec["gsm"];
    if (spec.contains("thickness_mm") && !spec["thickness_mm"].is_null())
        result["thickness_mm"] = spec["thickness_mm"];
    return result;
}
// A cut-fold sheet yields two nested strips. Count these before mapping a
// position to either printed face: top-bottom duplex reverses the back rows.
struct Creep {
    int strips;
    bool enabled;
    double caliper, inset;
    Creep(const J &j, const J &paper)
        : strips(j["imposition"] == "signature"  ? 1
                 : j["imposition"] == "cut-fold" ? 2
                                                 : 0),
          enabled(str(j, "creep", strips ? "auto" : "off") == "auto"),
          caliper(paper.at("thickness_mm")),
          inset(j.at("margin_mm").get<double>() + j.at("gutter_mm").get<double>()) {
        require(!enabled || strips, "automatic creep requires signature or cut-fold");
    }
    double estimate(int depth, double outer = 0) const {
        return round((outer + depth * caliper) * 1e6) / 1e6;
    }
    J summary(int count, double outer = -1) const {
        int layers = count * strips;
        double requested = outer < 0 ? estimate(max(0, layers - 1)) : estimate(strips - 1, outer);
        return {{"mode", enabled ? "auto" : "off"},
                {"nested_layers", layers},
                {"estimated_mm", requested},
                {"max_auto_mm", min(inset, requested)},
                {"max_shift_mm", enabled ? min(inset, requested) : 0.},
                {"limited", requested > inset + 1e-9}};
    }
    // Signs refer to each face as printed, regardless of reading direction.
    // Only translate the content rectangle. Never move trim or fold lines.
    void place(J &cell, int depth, int column, double outer = 0) const {
        const double shift = (column ? -1. : 1.) * min(estimate(depth, outer), inset);
        auto &box = cell.at("box_mm");
        J moved = box;
        for (int edge : {0, 2})
            moved[edge] = box[edge].get<double>() + shift;
        cell["box_before_mm"] = box;
        cell["box_auto_mm"] = moved;
        cell["auto_creep_mm"] = shift;
        cell["creep_mm"] = enabled ? shift : 0.;
        if (enabled)
            box = std::move(moved);
    }
};
// Physical packing can give two copies different calipers. Traverse each
// signature in binding order, independent of parent sheet and PDF order.
void gangThickness(const J &request, J &result) {
    using Key = pair<int, int>;
    map<Key, map<int, pair<J *, double>>> pieces;
    map<Key, double> extra;
    for (auto &sheet : result["items"]) {
        double mm = result["stocks"].at(integer(sheet, "stock_id") - 1)["thickness_mm"];
        for (auto &piece : sheet["pieces"])
            pieces[{piece["book"], piece["copy"]}][piece["book_sheet"]] = {&piece, mm};
    }
    for (const auto &s : result["inserts"])
        extra[{s["book"], s["copy"]}] += s["thickness_mm"].get<double>();
    auto rounded = [](double value) { return round(value * 1e6) / 1e6; };
    for (auto &info : result["books"]) {
        int id = info["id"];
        const auto &spec = request["books"].at(id - 1);
        Creep creep(spec, paperSettings(spec));
        J details = arr();
        for (int copy = 1; copy <= integer(info, "copies"); ++copy) {
            Key k{id, copy};
            auto &ordered = pieces[k];
            double total = extra[k];
            J batches = info["batches"];
            int index = 0;
            for (auto &batch : batches) {
                double outer = 0, stack = 0;
                int count = batch["sheets"], layers = integer(batch, "paper_layers") / count;
                double first = ordered.at(index + 1).second;
                bool same = true;
                for (int i = 0; i < count; ++i) {
                    auto [piece, mm] = ordered.at(++index);
                    stack += layers * mm;
                    same &= mm == first;
                    if (!creep.strips)
                        continue;
                    creep.caliper = mm;
                    for (auto side : {"front", "back"}) {
                        int slot = 0;
                        for (auto &cell : piece->at(side)) {
                            cell["box_mm"] = cell["box_before_mm"];
                            creep.place(cell, slot / 2, slot % 2, outer);
                            ++slot;
                        }
                    }
                    if (i + 1 == count)
                        batch["creep"] = creep.summary(count, outer);
                    outer += mm * creep.strips;
                }
                if (same)
                    batch["thickness_mm"] = first;
                else
                    batch.erase("thickness_mm");
                batch["estimated_stack_mm"] = rounded(stack);
                total += stack;
            }
            details.push_back({{"copy", copy},
                               {"estimated_stack_mm", rounded(total)},
                               {"batches", std::move(batches)}});
        }
        info["estimated_stack_mm"] = details.front()["estimated_stack_mm"];
        info["batches"] = details.front()["batches"];
        info["copy_details"] = std::move(details);
    }
}
struct Layout {
    Size paper, leaf;
    J paperInfo;
    Creep creep;
    string mode;
    bool folded, center, simplex;
    int r, c, limit, copyRows, copyCols;
    double margin, gutter;
    string flip, binding;
    Layout(const J &j)
        : paper(dimensions(j.at("paper"), str(j, "orientation"))), paperInfo(paperSettings(j)),
          creep(j, paperInfo), mode(j.at("imposition")), folded(mode != "cut-stack"),
          center(mode == "signature" && j.at("signature_padding") == "center"),
          simplex(mode == "mini-zine"), r(j.at("rows")), c(j.at("cols")), limit(j.at("batch_size")),
          copyRows(j.at("copy_grid")[0]), copyCols(j.at("copy_grid")[1]),
          margin(j.at("margin_mm")), gutter(j.at("gutter_mm")), flip(j.at("flip")),
          binding(j.at("binding")) {
        if (folded) {
            require(r == (mode == "signature" ? 1 : 2) && c == (simplex ? 4 : 2),
                    mode + " requires a fixed grid; omit rows and cols");
            if (simplex || mode == "quarto") {
                require(limit <= 1, mode + " makes one independent booklet per sheet");
                limit = 1;
            }
        }
        leaf = j.contains("leaf_mm") && !j["leaf_mm"].is_null() ? pairSize(j["leaf_mm"])
                                                                : Size{paper.w / columns(), paper.h / rows()};
        // A fixed folding grid must fit every stock after trimming the outer edges.
        // Preserve the requested aspect ratio and never resize an explicit leaf.
        if (folded && (!j.contains("leaf_mm") || j["leaf_mm"].is_null())) {
            double scale = 1;
            auto include = [&](const J &s) {
                auto p = dimensions(s["paper"], str(s, "orientation"));
                double fit = ratio(p);
                if (str(s, "orientation").empty())
                    fit = max(fit, ratio({p.h, p.w}));
                scale = min(scale, fit);
            };
            if (j.contains("stocks") && !j["stocks"].is_null())
                for (const auto &s : j["stocks"])
                    include(s);
            set<int> independent;
            for (const auto &rule : j["specials"])
                if (rule["kind"] != "spread") {
                    independent.insert(integer(rule, "source"));
                    independent.insert(integer(rule, "back"));
                }
            for (const auto &rule : j["print_rules"])
                if (rule.contains("paper") && !rule["paper"].is_null() &&
                    !independent.contains(rule["source"]))
                    include(rule);
            if (scale < 1 - 1e-10)
                leaf = {floor(leaf.w * scale * 1e6) / 1e6, floor(leaf.h * scale * 1e6) / 1e6};
        }
        require(min(leaf.w, leaf.h) >= 20 && leaf.w > 2 * margin + gutter && leaf.h > 2 * margin,
                "leaf must be at least 20 mm on each side with room for the insets");
    }
    // r,c are per copy. Physical duplex mirroring is over the entire parent sheet.
    int rows() const { return r * copyRows; }
    int columns() const { return c * copyCols; }
    int copies() const { return copyRows * copyCols; }
    double ratio(Size p) const { return min(p.w / (columns() * leaf.w), p.h / (rows() * leaf.h)); }
    bool vertical() const { return (flip == "long") == (paper.w <= paper.h); }
    int capacity() const { return r * c * (simplex ? 1 : 2); }
    double dx() const { return max(0., (paper.w - columns() * leaf.w) / 2); }
    double dy() const { return max(0., (paper.h - rows() * leaf.h) / 2); }
    J meta() const {
        require(columns() * leaf.w <= paper.w + 2e-8 && rows() * leaf.h <= paper.h + 2e-8,
                "finished leaf grid does not fit paper");
        auto cuts = [&](double start, double size, int count, int block, double edge) {
            J a = arr();
            for (int i = 0; i <= count; i++) {
                if (folded && i % block)
                    continue;
                double p = start + i * size;
                if (p > 1e-8 && p < edge - 1e-8)
                    a.push_back(p);
            }
            return a;
        };
        J info = {{"paper_mm", paper.json()},
                  {"grid", {rows(), columns()}},
                  {"axis", vertical() ? "left-right" : "top-bottom"},
                  {"flip", flip},
                  {"capacity", capacity()},
                  {"cuts_mm", {{"x", cuts(dx(), leaf.w, columns(), c, paper.w)},
                               {"y", cuts(dy(), leaf.h, rows(), r, paper.h)}}}};
        if (copies() > 1) {
            info["offset_mm"] = {dx(), dy()};
            info["copy_grid"] = {copyRows, copyCols};
            info["copies"] = copies();
            info["grid_per_copy"] = {r, c};
        }
        return info;
    }
};
struct Page {
    int id;
    string half = "";
    double split = 0;
};
using Rules = map<int, J>;
static J printing(const Rules &rules, int front, int back) {
    auto findRule = [&](int i) -> J {
        auto it = rules.find(i);
        return it == rules.end() ? J(nullptr) : it->second;
    };
    auto a = findRule(front), b = findRule(back);
    if (a.is_null())
        return b;
    if (b.is_null())
        return a;
    require(a == b, "conflicting print rules on duplex leaf for sources " + to_string(front) +
                        ", " + to_string(back));
    return a;
}
static J insertPlan(const Layout &l, const J &rule, const J &print, int index, int after) {
    Size p = l.paper, trim = pairSize(rule["trim_mm"]);
    string orientation = str(rule, "orientation");
    if (print.contains("paper")) {
        p = dimensions(print["paper"]);
        orientation = "";
    } else
        p = dimensions(rule.contains("paper") && !rule["paper"].is_null() ? rule["paper"]
                                                                          : p.json(),
                       orientation);
    auto [tw, th] = trim;
    auto [lw, lh] = l.leaf;
    if (orientation.empty() && (tw > p.w || th > p.h) && tw <= p.h && th <= p.w)
        swap(p.w, p.h);
    string src = "source " + rule["source"].dump() + ": ";
    require(tw <= p.w && th <= p.h, src + "trim does not fit paper; select larger stock");
    double m = l.margin, g = l.gutter, d = rule["clearance_mm"];
    require(tw > 2 * m + g && th > 2 * m, src + "margins leave no printable area");
    double left = (p.w - tw) / 2, top = (p.h - th) / 2, right = left + tw, bottom = top + th;
    bool bound = l.binding == "right";
    J folds = arr(), warnings = arr(), relief = nullptr;
    if (rule["kind"] == "foldout") {
        require(tw > lw || th > lh, src + "foldout must exceed body width or height");
        if (tw > lw) {
            require(tw - lw + g + d <= lw + 1e-8,
                    src + "folded wing enters spine clearance; maximum width " +
                        num(2 * lw - g - d) + " mm");
            folds.push_back({{"axis", "x"},
                             {"at_mm", bound ? right - lw : left + lw},
                             {"from_edge", bound ? "left" : "right"},
                             {"flap_mm", tw - lw}});
        }
        if (th > lh) {
            require(th - lh + d <= lh + 1e-8,
                    src + "vertical flap too long; maximum height " + num(2 * lh - d) + " mm");
            folds.push_back({{"axis", "y"},
                             {"at_mm", top + lh},
                             {"from_edge", "bottom"},
                             {"flap_mm", th - lh}});
            double notch = g + d;
            require(notch < min(tw, lw) && notch + 2 * m < tw,
                    src + "insufficient space for bottom flap relief");
            if (notch) {
                relief = {bound ? right - notch : left, top + lh, bound ? right : left + notch,
                          bottom};
                g = notch;
            }
            warnings.push_back("check_bottom_flap_at_binding_before_gluing_or_punching");
        }
        if (folds.size() > 1)
            warnings.push_back("test_two_axis_fold_with_actual_stock");
    } else if (tw > lw || th > lh)
        warnings.push_back("flat_insert_extends_beyond_body");
    if (min(left, top) < 5)
        warnings.push_back("limited_space_for_external_marks_use_dimensions");
    string flip = str(rule, "flip", l.flip);
    bool lr = (flip == "long") == (p.w <= p.h);
    double x = left + m + (bound ? 0 : g), y = top + m, u = right - m - (bound ? g : 0),
           v = bottom - m;
    J back = lr ? J{p.w - u, y, p.w - x, v} : J{x, p.h - v, u, p.h - y};
    J result = {{"file", partName("insert", index)},
                {"kind", rule["kind"]},
                {"sides", integer(rule, "back") ? 2 : 1},
                {"after_body_position", after},
                {"after_body_leaf", after / 2},
                {"assembled_leaf", after / 2 + index},
                {"binding", l.binding},
                {"paper_mm", p.json()},
                {"trim_mm", trim.json()},
                {"trim_box_mm", {left, top, right, bottom}},
                {"closed_mm", folds.empty() ? trim.json() : J{min(tw, lw), min(th, lh)}},
                {"folds", folds},
                {"relief_box_mm", relief},
                {"flip", flip},
                {"axis", lr ? "left-right" : "top-bottom"},
                {"front", {{"source", rule["source"]}, {"rotation", 0}, {"box_mm", {x, y, u, v}}}},
                {"back",
                 {{"source", rule.contains("back") ? rule["back"] : J(nullptr)},
                  {"rotation", lr ? 0 : 180},
                  {"box_mm", back}}},
                {"warnings", warnings}};
    result.update(paperSettings(print, paperSettings(rule, l.paperInfo)));
    if (!print.is_null()) {
        result["mode"] = print["mode"];
        result["media"] = print["media"];
    }
    return result;
}
struct Book {
    vector<Page> pages;
    Rules print;
    J inserts = arr(), spreads = arr(), blanks = arr(), confirmed = arr();
    Book(const J &j, const Layout &l, const IDs &seq) {
        map<int, int> loc;
        for (int i = 0; i < int(seq.size()); ++i)
            loc[seq[i]] = i;
        Rules specials;
        set<int> used, backs;
        for (auto rule : j.at("print_rules")) {
            int id = rule["source"];
            require(loc.contains(id) && !print.contains(id),
                    "unknown or duplicate print rule source");
            for (auto k : {"paper", "paper_profile", "thickness_mm"})
                if (rule.contains(k) && rule[k].is_null())
                    rule.erase(k);
            require(rule.contains("paper") ||
                        (rule["media"] == "" && !rule.contains("paper_profile") &&
                         !rule.contains("thickness_mm") && !rule.contains("gsm")),
                    "provide paper size for separate media");
            confirmed.push_back(rule);
            rule.erase("source");
            print[id] = rule;
        }
        for (const auto &r : j.at("specials")) {
            int id = r["source"], back = integer(r, "back");
            require(loc.contains(id) && used.insert(id).second,
                    "unknown or duplicate special source " + to_string(id));
            specials[id] = r;
            if (back) {
                require(used.insert(back).second && loc.contains(back) && loc[back] == loc[id] + 1,
                        "back must be unused and follow its front after moves");
                backs.insert(back);
            }
        }
        for (int id : seq) {
            if (backs.contains(id))
                continue;
            if (!specials.contains(id)) {
                pages.push_back({id});
                continue;
            }
            const auto &r = specials.at(id);
            bool spread = r["kind"] == "spread";
            if (pages.size() % 2 != spread) {
                require(j["alignment"] != "strict", "blank needed before " + str(r, "kind") +
                                                        " at body position " +
                                                        to_string(pages.size() + 1));
                pages.push_back({0});
                blanks.push_back(
                    {{"position", pages.size()}, {"before_source", id}, {"reason", r["kind"]}});
            }
            if (spread) {
                J halves = l.binding == "left" ? J{"left", "right"} : J{"right", "left"};
                spreads.push_back({{"source", id},
                                   {"first", pages.size() + 1},
                                   {"halves", halves},
                                   {"split", r["split"]}});
                for (auto &half : halves)
                    pages.push_back({id, half.get<string>(), r["split"]});
            } else
                inserts.push_back(insertPlan(l, r, printing(print, id, integer(r, "back")),
                                             inserts.size() + 1, pages.size()));
        }
    }
};
// One source of truth for placement, stock allocation, creep and assembly.
struct Section {
    int from, end, sheets, gap; // half-open body range; gap is an absolute page number
};
static vector<Section> divideBook(const Layout &l, const Book &book, const string &mode,
                                  const J &breaks) {
    const int n = book.pages.size(), cap = l.capacity();
    require((mode == "custom") == !breaks.empty(),
            "custom requires signature_breaks; other modes do not accept breaks");
    require(mode == "fixed" || l.creep.strips, "signature division requires signature or cut-fold");
    vector<Section> result;
    if (!l.folded || !n) {
        require(breaks.empty(), "no body pages for signature breaks");
        return result;
    }
    int from = 0;
    auto append = [&](int end) {
        int length = end - from, sheets = ceilDiv(length, cap);
        require(!l.limit || sheets <= l.limit, "custom signature exceeds batch_size at P" +
                                                   to_string(from + 1));
        int gap = l.center && length % 4 == 2 ? end - 2 * sheets + 1 : 0;
        result.push_back({from, end, sheets, gap});
        from = end;
    };
    if (mode == "custom") {
        for (int end : breaks) {
            require(end > from && end < n && end % 2 == 0,
                    "signature breaks must be increasing even body positions before P" +
                        to_string(n));
            require(book.pages[end - 1].half.empty(),
                    "signature break splits a spread at P" + to_string(end));
            append(end);
        }
        append(n);
    } else {
        int total = ceilDiv(n, cap), limit = l.limit ? l.limit : total;
        int groups = ceilDiv(total, limit);
        for (int i = 0; i < groups; ++i) {
            int count = mode == "balanced" ? total / groups + (i < total % groups) : limit;
            append(min(n, from + count * cap));
        }
    }
    return result;
}

static int bodyPosition(int pos, int gap) {
    if (gap && pos > gap)
        return pos <= gap + 2 ? 0 : pos - 2;
    return pos;
}
// A folded batch stays together even when each nested sheet uses a different PDF.
struct Allocation {
    const Layout *layout;
    int stock, fileSheet;
    double outer; // Combined thickness of preceding strips within this signature.
};
struct Output {
    const Book &book;
    const vector<Section> &sections;
    bool reportSections;
    string detail;
    int target = 0, sheets = 0, batches = 0, padding = 0;
    J items = arr();
    J maxCreep = nullptr;
    void run(const Layout &baseLayout, int from, int end, int stock = 0, int fileBase = 0,
             const vector<Allocation> &allocation = {}, int gap = 0) {
        int cap = baseLayout.capacity(), total = ceilDiv(end - from, cap),
            limit = baseLayout.limit ? baseLayout.limit : max(1, total);
        int chosen = target ? target : 1;
        if (detail == "all" || (detail == "first" && sheets < chosen && chosen <= sheets + total)) {
            for (int base = 0; base < total; base += limit) {
                int count = min(limit, total - base), a = from + base * cap,
                    b = min(end, a + cap * count);
                if (detail == "first" &&
                    !(sheets + base < chosen && chosen <= sheets + base + count))
                    continue;
                J batch = {{"batch", batches + base / limit + 1},
                           {"first", a + 1},
                           {"last", b},
                           {"sheets", count},
                           {"piles", arr()},
                           {"empty_leaves", (count * cap - b + a) / 2},
                           {"items", arr()}};
                if (!allocation.empty()) {
                    double sum = 0;
                    for (int i = 0; i < count; ++i)
                        sum += allocation.at(base + i).layout->creep.caliper;
                    batch["estimated_stack_mm"] =
                        round(sum * baseLayout.r * baseLayout.c * 1e6) / 1e6;
                }
                if (baseLayout.creep.strips) {
                    if (allocation.empty())
                        batch["creep"] = baseLayout.creep.summary(count);
                    else {
                        const auto &inner = allocation.at(base + count - 1);
                        batch["creep"] = inner.layout->creep.summary(count, inner.outer);
                    }
                }
                if (stock)
                    batch["stock_id"] = stock;
                if (baseLayout.folded) {
                    batch["empty_leaves"] = 0;
                    batch["padding"] = count * cap - b + a;
                    if (reportSections)
                        batch["center_blank_after"] = gap ? J(gap) : J(nullptr);
                }
                for (int k = 0; !baseLayout.folded && k < cap / 2; k++) {
                    int p = a + 2 * k * count + 1;
                    batch["piles"].push_back(p <= b ? J{p, min(b, p + 2 * count - 1)} : J(nullptr));
                }
                for (int i = 0; i < count; i++) {
                    int sn = sheets + base + i + 1;
                    if (detail == "first" && chosen != sn)
                        continue;
                    const auto *choice = allocation.empty() ? nullptr : &allocation.at(base + i);
                    const Layout &l = choice ? *choice->layout : baseLayout;
                    J sheet = {{"sheet", sn}, {"front", arr()}, {"back", arr()}};
                    if (choice) {
                        sheet["stock_id"] = choice->stock;
                        sheet["file_sheet"] = choice->fileSheet;
                    }
                    if (l.folded)
                        sheet["layer"] = i + 1;
                    if (stock)
                        sheet["file_sheet"] = fileBase + base + i + 1;
                    const int rows = l.rows(), cols = l.columns();
                    for (int slot0 = 0; slot0 < rows * cols; slot0++) {
                        int row = slot0 / cols, col = slot0 % cols;
                        int y = row % l.r, x = col % l.c, k = y * l.c + x;
                        int other = l.vertical() ? row * cols + (cols - 1 - col)
                                                 : (rows - 1 - row) * cols + col;
                        for (int face = 0; face < (l.simplex ? 1 : 2); ++face) {
                            int pos = a + 2 * (k * count + i) + 1 + face, slot = face ? other : slot0;
                            bool turned = face && !l.vertical();
                            if (l.folded) {
                                auto page =
                                    foldedPage(l.mode, l.binding == "right", x, y, face, i, count);
                                pos = a + page.number;
                                turned ^= page.inverted;
                            }
                            bool right = (l.binding == "right") == bool(pos % 2);
                            double left = l.dx() + (slot % cols) * l.leaf.w +
                                          (l.margin + (right == turned ? l.gutter : 0)),
                                   top = l.dy() + (slot / cols) * l.leaf.h + l.margin;
                            J cell = {{"position", nullptr},
                                      {"source", nullptr},
                                      {"pile", k + 1},
                                      {"rotation", turned ? 180 : 0},
                                      {"box_mm",
                                       {left, top, left + l.leaf.w - 2 * l.margin - l.gutter,
                                        top + l.leaf.h - 2 * l.margin}}};
                            if (l.copies() > 1)
                                cell["copy"] = row / l.r * l.copyCols + col / l.c + 1;
                            if (l.folded) {
                                cell["pile"] = l.mode == "cut-fold" ? 2 * i + y + 1 : i + 1;
                                if (l.creep.strips)
                                    l.creep.place(cell, choice ? y : i * l.creep.strips + y,
                                                  slot % l.c, choice ? choice->outer : 0);
                                pos = bodyPosition(pos, gap);
                                if (!pos || pos > b)
                                    cell["blank"] = "padding";
                            }
                            if (pos && pos <= b) {
                                auto &page = book.pages.at(pos - 1);
                                cell["position"] = pos;
                                if (page.id)
                                    cell["source"] = page.id;
                                else
                                    cell["blank"] = "alignment";
                                if (!page.half.empty()) {
                                    cell["half"] = page.half;
                                    cell["split"] = page.split;
                                }
                            }
                            sheet[face ? "back" : "front"][slot] = std::move(cell);
                        }
                    }
                    batch["items"].push_back(std::move(sheet));
                }
                items.push_back(std::move(batch));
            }
        }
        batches += ceilDiv(total, limit);
        sheets += total;
        padding += total * cap - (end - from);
    }
};

static void foldMetadata(J &p, const Layout &l, bool animate) {
    p["imposition"] = l.mode;
    if (p.contains("id")) {
        p["binding"] = l.binding;
        p["leaf_mm"] = l.leaf.json();
    }
    if (l.dx() || l.dy() || l.mode == "signature")
        p["offset_mm"] = {l.dx(), l.dy()};
    if (l.mode == "signature" && l.copies() == 1)
        p["fold_mm"] = l.paper.w / 2;
    if (l.mode == "cut-fold") {
        auto &ys = p["cuts_mm"]["y"];
        for (int i = 0; i < l.copyRows; ++i)
            ys.push_back(l.dy() + (2 * i + 1) * l.leaf.h);
        sort(ys.begin(), ys.end());
    }
    if (l.simplex) {
        p["axis"] = "simplex";
        p["flip"] = nullptr;
    }
    if (l.copies() > 1) {
        // Animate a single trimmed copy. Panel indices still address the full PDF face.
        p["sides"] = l.simplex ? 1 : 2;
        J local = {{"paper_mm", {l.c * l.leaf.w, l.r * l.leaf.h}},
                   {"thickness_mm", l.creep.caliper}};
        foldingProgram(local, l.mode, l.binding == "right", l.vertical(), l.leaf, animate);
        p["fold_steps"] = std::move(local["fold_steps"]);
        p["fold_steps"][0]["instruction"] = "先按份裁开。每份分别操作。" +
                                            str(p["fold_steps"][0], "instruction");
        p["fold_sheet_mm"] = local["paper_mm"];
        p["fold_guides_mm"] = local["guides_mm"];
        auto &marks = p["guides_mm"] = arr();
        for (int y = 0; y < l.copyRows; ++y)
            for (int x = 0; x < l.copyCols; ++x)
                for (auto mark : local["guides_mm"]) {
                    auto &line = mark["segment"];
                    for (int k : {0, 2}) {
                        line[k] = line[k].get<double>() + l.dx() + x * l.c * l.leaf.w;
                        line[k + 1] = line[k + 1].get<double>() + l.dy() + y * l.r * l.leaf.h;
                    }
                    marks.push_back(std::move(mark));
                }
        if (animate) {
            for (auto &panel : local["animation"]["panels"]) {
                int index = panel["front"], x = index % l.c, y = index / l.c;
                panel["front"] = y * l.columns() + x;
                if (!l.simplex)
                    panel["back"] = l.vertical() ? y * l.columns() + l.columns() - 1 - x
                                                 : (l.rows() - 1 - y) * l.columns() + x;
            }
            p["animation"] = std::move(local["animation"]);
        }
    } else if (l.mode != "signature" || animate || p.contains("id")) {
        p["sides"] = l.simplex ? 1 : 2;
        foldingProgram(p, l.mode, l.binding == "right", l.vertical(), l.leaf, animate);
    }
}

static J makeStock(Layout &l, const J &s, int id, bool fixed) {
    if (!fixed) {
        auto orientation = str(s, "orientation");
        Size p = dimensions(s["paper"], orientation);
        l.flip = str(s, "flip", l.flip);
        if (l.folded) {
            if (orientation.empty() && l.ratio({p.h, p.w}) > l.ratio(p))
                swap(p.w, p.h);
            require(l.ratio(p) >= 1 - 1e-10, "stock " + to_string(id) + ": folded grid requires " +
                                                 num(l.columns() * l.leaf.w) + " x " + num(l.rows() * l.leaf.h) +
                                                 " mm");
            l.paper = p;
        } else {
            auto fit = [&](Size q) {
                return pair{min(8, int((q.h + 1e-8) / (l.leaf.h * l.copyRows))),
                            min(8, int((q.w + 1e-8) / (l.leaf.w * l.copyCols)))};
            };
            auto count = [&](Size q) {
                auto [r, c] = fit(q);
                return r * c;
            };
            if (orientation.empty() && count({p.h, p.w}) > count(p))
                swap(p.w, p.h);
            require(count(p) > 0, "stock " + to_string(id) + ": cannot fit one leaf on paper");
            l.paper = p;
            tie(l.r, l.c) = fit(p);
        }
    }
    J stock = l.meta();
    l.paperInfo = paperSettings(s, l.paperInfo);
    l.creep.caliper = l.paperInfo["thickness_mm"];
    stock.update(l.paperInfo);
    string label = str(s, "label");
    if (label.empty())
        label = s["paper"].is_string() ? str(s, "paper")
                                       : num(l.paper.w) + " × " + num(l.paper.h) + " mm";
    stock.update({{"id", id},
                  {"label", label},
                  {"mode", str(s, "mode", "default")},
                  {"available", s.contains("sheets") ? s["sheets"] : J(nullptr)},
                  {"sources", s.contains("sources") ? s["sources"] : J(nullptr)},
                  {"file", partName("body", id)},
                  {"offset_mm", {l.dx(), l.dy()}},
                  {"sheets", 0},
                  {"padding", 0},
                  {"pdf_pages", 0}});
    return stock;
}
static J mixed(const J &j, const Layout &l, const Book &book, Output &out) {
    const bool fixed = !j.contains("stocks") || j["stocks"].is_null();
    J supplies = fixed ? J::array({J{{"paper", j["paper"]}}}) : j.at("stocks");
    set<int> ids;
    for (auto &p : book.pages)
        ids.insert(p.id);
    map<string, int> extra;
    for (auto &rule : book.confirmed) {
        int id = rule["source"];
        if (!ids.contains(id) || !rule.contains("paper"))
            continue;
        J key = rule;
        key.erase("source");
        string k = key.dump();
        if (!extra.contains(k)) {
            extra[k] = supplies.size();
            string label = str(rule, "media");
            supplies.push_back({{"mode", rule["mode"]},
                                {"paper", rule["paper"]},
                                {"label", label.empty() ? "专用纸" : label},
                                {"sources", arr()}});
            for (auto field : {"paper_profile", "thickness_mm", "gsm"})
                if (rule.contains(field))
                    supplies.back()[field] = rule[field];
        }
        supplies[extra.at(k)]["sources"].push_back(id);
    }
    J stocks = arr();
    vector<Layout> layouts;
    map<int, int> reserved;
    IDs consumed(supplies.size()), general;
    for (int i = 0; i < int(supplies.size()); ++i) {
        auto &s = supplies[i];
        layouts.push_back(l);
        stocks.push_back(makeStock(layouts.back(), s, i + 1, fixed && i == 0));
        if (!s.contains("sources") || s["sources"].is_null()) {
            general.push_back(i);
            continue;
        }
        for (int id : positions(s["sources"], 10000)) {
            require(ids.contains(id), "source " + to_string(id) + " is not a body page");
            require(reserved.emplace(id, i).second,
                    "source " + to_string(id) + " assigned to multiple stocks");
        }
    }
    map<pair<int, string>, int> variants;
    size_t next = 0;
    auto freeSheets = [&](int k) { return integer(stocks[k], "available", 10000) - consumed[k]; };
    auto chooseSupply = [&](int supply, int pos) {
        if (supply < 0) {
            while (next < general.size() && !freeSheets(general[next]))
                ++next;
            require(next < general.size(), "insufficient general stock at P" + to_string(pos));
            supply = general[next];
        }
        require(freeSheets(supply) > 0, "insufficient reserved stock " + to_string(supply + 1));
        return supply;
    };
    auto variant = [&](int supply, const string &m) {
        int index = supply;
        if (m != str(stocks[supply], "mode")) {
            auto key = make_pair(supply, m);
            if (!variants.contains(key)) {
                int id = stocks.size() + 1;
                J copy = stocks[supply];
                copy.update({{"id", id},
                             {"file", partName("body", id)},
                             {"mode", m},
                             {"shared_supply", supply + 1},
                             {"available", nullptr},
                             {"sources", nullptr},
                             {"sheets", 0},
                             {"padding", 0},
                             {"pdf_pages", 0}});
                variants[key] = id - 1;
                stocks.push_back(std::move(copy));
            }
            index = variants[key];
        }
        return index;
    };
    int n = book.pages.size();
    if (l.folded) {
        // Resolve requests against final physical panels, including both halves of
        // a spread and the centre blank. Supply changes must never split a signature.
        const int cap = l.capacity();
        for (const auto &[from, end, count, gap] : out.sections) {
            vector<Allocation> selected;
            double outer = 0;
            for (int i = 0; i < count; ++i) {
                const int sn = out.sheets + i + 1;
                int reservedStock = -1, paperSource = 0, modeSource = 0, padding = 0;
                string mode;
                auto conflict = [&](string what, int previous, int id) {
                    return "folded sheet " + to_string(sn) + ": conflicting " + what +
                           " for sources " + to_string(previous) + ", " + to_string(id);
                };
                for (int k = 0; k < cap; ++k) {
                    const int panel = k % (l.r * l.c), face = k / (l.r * l.c);
                    auto page = foldedPage(l.mode, l.binding == "right", panel % l.c, panel / l.c,
                                           face, i, count);
                    int pos = bodyPosition(from + page.number, gap);
                    if (!pos || pos > end) {
                        ++padding;
                        continue;
                    }
                    int id = book.pages.at(pos - 1).id;
                    if (reserved.contains(id)) {
                        require(reservedStock < 0 || reservedStock == reserved[id],
                                conflict("stocks", paperSource, id));
                        reservedStock = reserved[id];
                        paperSource = id;
                    }
                    if (book.print.contains(id)) {
                        string m = str(book.print.at(id), "mode");
                        require(mode.empty() || mode == m, conflict("print rules", modeSource, id));
                        mode = m;
                        modeSource = id;
                    }
                }
                int supply = chooseSupply(reservedStock, from + 1);
                int index = variant(supply, mode.empty() ? str(stocks[supply], "mode") : mode);
                auto &stock = stocks[index];
                auto &layout = layouts[supply];
                int number = integer(stock, "sheets") + 1;
                stock["sheets"] = number;
                stock["pdf_pages"] = number * (l.simplex ? 1 : 2);
                stock["padding"] = integer(stock, "padding") + padding;
                ++consumed[supply];
                selected.push_back({&layout, index + 1, number, outer});
                outer += layout.creep.caliper * l.creep.strips;
            }
            if (l.creep.strips) {
                const auto &last = selected.back();
                auto info = last.layout->creep.summary(count, last.outer);
                if (out.maxCreep.is_null() || info["estimated_mm"] > out.maxCreep["estimated_mm"])
                    out.maxCreep = std::move(info);
            }
            out.run(l, from, end, 0, 0, selected, gap);
        }
        for (auto &s : stocks) {
            int supply = integer(s, "shared_supply", s["id"]);
            foldMetadata(s, layouts.at(supply - 1),
                         j.value("animation", false) && integer(s, "sheets") > 0);
        }
    } else {
        vector<pair<int, string>> assigned;
        for (int i = 0; i < n; i += 2) {
            int a = book.pages[i].id, b = i + 1 < n ? book.pages[i + 1].id : 0, supply = -1;
            for (int id : {a, b})
                if (reserved.contains(id)) {
                    require(supply < 0 || supply == reserved[id],
                            "conflicting stocks on duplex leaf at P" + to_string(i + 1));
                    supply = reserved[id];
                }
            assigned.emplace_back(supply, str(printing(book.print, a, b), "mode"));
        }
        for (int i = 0; i < int(assigned.size());) {
            int supply = chooseSupply(assigned[i].first, i * 2 + 1);
            auto &layout = layouts[supply];
            int cap = layout.capacity();
            int limit = freeSheets(supply) * cap / 2;
            auto mode = [&](int k) {
                return assigned[k].second.empty() ? str(stocks[supply], "mode")
                                                  : assigned[k].second;
            };
            auto m = mode(i);
            int end = i + 1;
            while (end < int(assigned.size()) && end - i < limit &&
                   assigned[end].first == assigned[i].first && mode(end) == m)
                end++;
            int index = variant(supply, m);
            J &stock = stocks[index];
            int count = ceilDiv((end - i) * 2, cap), last = min(n, end * 2);
            out.run(layout, i * 2, last, index + 1, integer(stock, "sheets"));
            consumed[supply] += count;
            stock["sheets"] = integer(stock, "sheets") + count;
            stock["pdf_pages"] = integer(stock, "sheets") * 2;
            stock["padding"] = integer(stock, "padding") + count * cap - (last - i * 2);
            i = end;
        }
    }
    for (auto &[key, value] : variants)
        stocks[key.first]["consumed"] = consumed[key.first];
    return stocks;
}

// Count retained paper layers at the binding edge. Folded blanks stay in
// the book. Each simplex zine contributes eight physical panels per sheet.
static void estimateStack(J &p, const Layout &l) {
    auto mm = [](double value) { return round(value * 1e6) / 1e6; };
    auto measure = [&](J &section, int count) {
        const double value = count * section.at("thickness_mm").get<double>();
        section["paper_layers"] = count;
        section["estimated_stack_mm"] = mm(value);
        return value;
    };
    int layers = 0;
    double total = 0;
    if (p.contains("stocks")) {
        for (auto &s : p["stocks"]) {
            int count =
                l.folded
                    ? integer(s, "sheets") * l.r * l.c
                    : ceilDiv(integer(s, "sheets") * integer(s, "capacity") - integer(s, "padding"),
                              2);
            total += measure(s, count);
            layers += count;
        }
    } else {
        layers = l.folded ? integer(p, "sheets") * l.r * l.c : ceilDiv(integer(p, "pages"), 2);
        total = layers * p["thickness_mm"].get<double>();
    }
    if (p.contains("inserts"))
        for (auto &item : p["inserts"]) {
            total += measure(item, 1);
            ++layers;
        }
    p["paper_layers"] = layers;
    p["estimated_stack_mm"] = mm(total);
    if (p.contains("batches"))
        for (auto &batch : p["batches"]) {
            if (l.folded && p.contains("stocks")) {
                batch["paper_layers"] = integer(batch, "sheets") * l.r * l.c;
                continue;
            }
            const auto &paper =
                batch.contains("stock_id") ? p["stocks"].at(integer(batch, "stock_id") - 1) : p;
            batch["thickness_mm"] = paper["thickness_mm"];
            int count = l.folded ? integer(batch, "sheets") * l.r * l.c
                                 : ceilDiv(integer(batch, "last") - integer(batch, "first") + 1, 2);
            measure(batch, count);
        }
}
J plan(const J &request, int n) {
    J j = request;
    bool proof = j["command"] == "proof";
    if (proof) {
        j["moves"] = arr();
        j["specials"] = arr();
        j["print_rules"] = arr();
        j["batch_size"] = 0;
        j["signature_breaks"] = arr();
        n = (j["imposition"] == "cut-stack" || j["imposition"] == "signature")
                ? 4 * integer(j, "rows") * integer(j, "cols")
                : 8;
    }
    auto seq = reorder(j, n)["order"].get<IDs>();
    Layout l(j);
    Book book(j, l, seq);
    bool mix = (j.contains("stocks") && !j["stocks"].is_null()) || !book.confirmed.empty();
    const bool subset = j.contains("subset");
    require(!subset || !j.contains("sheet"), "use subset.sheets without sheet");
    const auto &breaks = j.at("signature_breaks");
    const auto division = str(j, "signature_mode", breaks.empty() ? "fixed" : "custom");
    auto sections = divideBook(l, book, division, breaks);
    Output output{book, sections, division != "fixed",
                  subset ? "all" : str(j, "detail", "all"), integer(j, "sheet")};
    int pages = book.pages.size();
    const bool animate = j.value("animation", false);
    require(!animate || l.folded, "animation requires a folding imposition");
    J result = {{"pages", pages},
                {"leaf_mm", l.leaf.json()},
                {"binding", l.binding},
                {"margin_mm", l.margin},
                {"gutter_mm", l.gutter}};
    result.update(l.paperInfo);
    if (l.copies() > 1) {
        result["copy_grid"] = {l.copyRows, l.copyCols};
        result["copies"] = l.copies();
    }
    if (output.reportSections) {
        result["signature_mode"] = division;
        result["signature_breaks"] = j["signature_breaks"];
        result["signatures"] = arr();
        for (auto [from, end, count, gap] : sections)
            result["signatures"].push_back({{"first", from + 1}, {"last", end}, {"sheets", count},
                                            {"padding", count * l.capacity() - end + from},
                                            {"center_blank_after", gap ? J(gap) : J(nullptr)}});
    }
    if (l.mode == "signature") {
        int gap = sections.empty() || division == "custom" ? 0 : sections.back().gap;
        result["signature_padding"] = j["signature_padding"];
        result["center_blank_after"] = gap ? J(gap) : J(nullptr);
    }
    if (l.folded) {
        // An insert at a boundary follows the preceding signature's padding.
        size_t index = 0;
        int padding = 0;
        for (auto &insert : book.inserts) {
            int pos = insert["after_body_position"];
            while (index < sections.size() &&
                   (sections[index].end < pos ||
                    (division == "custom" && sections[index].end == pos))) {
                const auto &s = sections[index++];
                padding += s.sheets * l.capacity() - (s.end - s.from);
            }
            int extra = padding;
            if (index < sections.size() && sections[index].gap && pos > sections[index].gap)
                extra += 2;
            for (auto key : {"after_body_leaf", "assembled_leaf"})
                insert[key] = integer(insert, key) + extra / 2;
        }
    }
    if (mix) {
        if (l.folded) {
            result["imposition"] = l.mode;
            result["sides"] = l.simplex ? 1 : 2;
            result["grid"] = {l.rows(), l.columns()};
            result["capacity"] = l.capacity();
        }
        result["stocks"] = mixed(j, l, book, output);
        result["requires_bundle"] = true;
    } else {
        result.update(l.meta());
        if (l.folded)
            foldMetadata(result, l, animate);
        else
            output.run(l, 0, pages);
        for (auto [from, end, count, gap] : sections) {
            if (l.creep.strips && (output.maxCreep.is_null() ||
                                    count * l.creep.strips > integer(output.maxCreep, "nested_layers")))
                output.maxCreep = l.creep.summary(count);
            output.run(l, from, end, 0, 0, {}, gap);
        }
    }
    require(!output.target || (output.target <= output.sheets && output.detail == "first"),
            "sheet requires detail=first and a number within 1.." + to_string(output.sheets));
    int pdfPages = output.sheets * (l.simplex ? 1 : 2);
    result.update({{"sheets", output.sheets},
                   {"pdf_pages", pdfPages},
                   {"padding", output.padding},
                   {"batch_count", output.batches}});
    if (output.detail != "summary")
        result["batches"] = std::move(output.items);
    if (!j["specials"].empty() || !book.confirmed.empty()) {
        int inserts = book.inserts.size();
        result.update({{"source_pages", n},
                       {"spreads", book.spreads},
                       {"inserts", book.inserts},
                       {"alignment_blanks", book.blanks},
                       {"total_sheets", output.sheets + inserts},
                       {"total_pdf_pages", pdfPages + 2 * inserts},
                       {"assembled_leaves",
                        (l.folded ? output.sheets * l.capacity() / 2 : (pages + 1) / 2) + inserts},
                       {"requires_bundle", mix || inserts > 0}});
    }
    if (!book.confirmed.empty())
        result["print_rules"] = book.confirmed;
    if (l.creep.strips)
        result["creep"] =
            output.maxCreep.is_null()
                ? l.creep.summary(l.limit ? min(l.limit, output.sheets) : output.sheets)
                : output.maxCreep;
    estimateStack(result, l);
    // Independent inserts retain their own paper size. Each copy needs its own
    // independently selectable sheet. Stack thickness above is for one book.
    if (l.copies() > 1 && !book.inserts.empty()) {
        auto originals = std::move(result["inserts"]);
        int count = l.copies() * int(originals.size());
        require(count + output.sheets <= 10000, "too many physical sheets including inserts");
        auto &all = result["inserts"] = arr();
        for (int copy = 1; copy <= l.copies(); ++copy)
            for (auto item : originals) {
                item["copy"] = copy;
                item["file"] = partName("insert", all.size() + 1);
                all.push_back(std::move(item));
            }
        result["total_sheets"] = output.sheets + count;
        result["total_pdf_pages"] = pdfPages + 2 * count;
    }
    if (j.contains("printer") && !j.at("printer").empty()) {
        applyCalibrations(j.at("printer"), result);
        result["compatibility"] = checkPrinter(j.at("printer"), result);
    }
    if (subset) {
        result["subset"] = selectSheets(result, j.at("subset"));
        if (str(j, "detail") == "summary")
            result.erase("batches");
        else if (str(j, "detail") == "first" && !result["batches"].empty()) {
            auto &batches = result["batches"];
            batches.erase(batches.begin() + 1, batches.end());
            auto &items = batches[0]["items"];
            items.erase(items.begin() + 1, items.end());
        }
    }
    return result;
}
} // namespace mp
