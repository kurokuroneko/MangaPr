// SPDX-License-Identifier: AGPL-3.0-only
#include "core.hpp"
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
static Size pairSize(const J &p) {
    return {p.at(0), p.at(1)};
}
static Size dimensions(J paper, string dir = "") {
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
struct Layout {
    Size paper, leaf;
    int r, c, limit;
    double margin, gutter;
    string flip, binding;
    Layout(const J &j)
        : paper(dimensions(j.at("paper"), str(j, "orientation"))), r(j.at("rows")), c(j.at("cols")),
          limit(j.at("batch_size")), margin(j.at("margin_mm")), gutter(j.at("gutter_mm")),
          flip(j.at("flip")), binding(j.at("binding")) {
        leaf = j.contains("leaf_mm") && !j["leaf_mm"].is_null() ? pairSize(j["leaf_mm"])
                                                                : Size{paper.w / c, paper.h / r};
        require(min(leaf.w, leaf.h) >= 20 && leaf.w > 2 * margin + gutter && leaf.h > 2 * margin,
                "leaf must be at least 20 mm on each side with room for the insets");
    }
    bool vertical() const { return (flip == "long") == (paper.w <= paper.h); }
    int capacity() const { return r * c * 2; }
    double dx() const { return max(0., (paper.w - c * leaf.w) / 2); }
    double dy() const { return max(0., (paper.h - r * leaf.h) / 2); }
    J meta() const {
        require(c * leaf.w <= paper.w + 2e-8 && r * leaf.h <= paper.h + 2e-8,
                "finished leaf grid does not fit paper");
        auto cuts = [](double start, double size, int count, double edge) {
            J a = arr();
            for (int i = 0; i <= count; i++) {
                double p = start + i * size;
                if (p > 1e-8 && p < edge - 1e-8)
                    a.push_back(p);
            }
            return a;
        };
        return {{"paper_mm", paper.json()},
                {"grid", {r, c}},
                {"axis", vertical() ? "left-right" : "top-bottom"},
                {"flip", flip},
                {"capacity", capacity()},
                {"cuts_mm",
                 {{"x", cuts(dx(), leaf.w, c, paper.w)}, {"y", cuts(dy(), leaf.h, r, paper.h)}}}};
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
            if (rule.contains("paper") && rule["paper"].is_null())
                rule.erase("paper");
            require(rule.contains("paper") || rule["media"] == "",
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
struct Output {
    const Book &book;
    string detail;
    int target = 0, sheets = 0, batches = 0, padding = 0;
    J items = arr();
    void run(const Layout &l, int from, int end, int stock = 0, int fileBase = 0) {
        int cap = l.capacity(), total = ceilDiv(end - from, cap),
            limit = l.limit ? l.limit : max(1, total);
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
                if (stock)
                    batch["stock_id"] = stock;
                for (int k = 0; k < cap / 2; k++) {
                    int p = a + 2 * k * count + 1;
                    batch["piles"].push_back(p <= b ? J{p, min(b, p + 2 * count - 1)} : J(nullptr));
                }
                for (int i = 0; i < count; i++) {
                    int sn = sheets + base + i + 1;
                    if (detail == "first" && chosen != sn)
                        continue;
                    J sheet = {{"sheet", sn}, {"front", arr()}, {"back", arr()}};
                    if (stock)
                        sheet["file_sheet"] = fileBase + base + i + 1;
                    for (int k = 0; k < cap / 2; k++) {
                        int y = k / l.c, x = k % l.c;
                        int other =
                            l.vertical() ? y * l.c + (l.c - 1 - x) : (l.r - 1 - y) * l.c + x;
                        for (int face = 0; face < 2; ++face) {
                            int pos = a + 2 * (k * count + i) + 1 + face, slot = face ? other : k;
                            bool turned = face && !l.vertical();
                            bool right = (l.binding == "right") == bool(pos % 2);
                            double left = l.dx() + (slot % l.c) * l.leaf.w +
                                          (l.margin + (right == turned ? l.gutter : 0)),
                                   top = l.dy() + (slot / l.c) * l.leaf.h + l.margin;
                            J cell = {{"position", nullptr},
                                      {"source", nullptr},
                                      {"pile", k + 1},
                                      {"rotation", turned ? 180 : 0},
                                      {"box_mm",
                                       {left, top, left + l.leaf.w - 2 * l.margin - l.gutter,
                                        top + l.leaf.h - 2 * l.margin}}};
                            if (pos <= b) {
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

static J makeStock(Layout &l, const J &s, int id, bool fixed) {
    if (!fixed) {
        auto orientation = str(s, "orientation");
        Size p = dimensions(s["paper"], orientation);
        l.flip = str(s, "flip", l.flip);
        auto fit = [&](Size q) {
            return pair{min(8, int((q.h + 1e-8) / l.leaf.h)), min(8, int((q.w + 1e-8) / l.leaf.w))};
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
    J stock = l.meta();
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
    vector<pair<int, string>> assigned;
    int n = book.pages.size();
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
    map<pair<int, string>, int> variants;
    size_t next = 0;
    for (int i = 0; i < int(assigned.size());) {
        int supply = assigned[i].first;
        auto freeSheets = [&](int k) {
            return integer(stocks[k], "available", 10000) - consumed[k];
        };
        if (supply < 0) {
            while (next < general.size() && !freeSheets(general[next]))
                next++;
            require(next < general.size(),
                    "insufficient general stock at P" + to_string(i * 2 + 1));
            supply = general[next];
        }
        auto &layout = layouts[supply];
        int cap = layout.capacity();
        int limit = freeSheets(supply) * cap / 2;
        require(limit > 0, "insufficient reserved stock " + to_string(supply + 1));
        auto mode = [&](int k) {
            return assigned[k].second.empty() ? str(stocks[supply], "mode") : assigned[k].second;
        };
        auto m = mode(i);
        int end = i + 1;
        while (end < int(assigned.size()) && end - i < limit &&
               assigned[end].first == assigned[i].first && mode(end) == m)
            end++;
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
        J &stock = stocks[index];
        int count = ceilDiv((end - i) * 2, cap), last = min(n, end * 2);
        out.run(layout, i * 2, last, index + 1, integer(stock, "sheets"));
        consumed[supply] += count;
        stock["sheets"] = integer(stock, "sheets") + count;
        stock["pdf_pages"] = integer(stock, "sheets") * 2;
        stock["padding"] = integer(stock, "padding") + count * cap - (last - i * 2);
        i = end;
    }
    for (auto &[key, value] : variants)
        stocks[key.first]["consumed"] = consumed[key.first];
    return stocks;
}

J plan(const J &request, int n) {
    J j = request;
    bool proof = j["command"] == "proof";
    if (proof) {
        j["moves"] = arr();
        j["specials"] = arr();
        j["print_rules"] = arr();
        j["batch_size"] = 0;
        n = 4 * integer(j, "rows") * integer(j, "cols");
    }
    auto seq = reorder(j, n)["order"].get<IDs>();
    Layout l(j);
    Book book(j, l, seq);
    bool mix = (j.contains("stocks") && !j["stocks"].is_null()) || !book.confirmed.empty();
    Output output{book, str(j, "detail", "all"), integer(j, "sheet")};
    int pages = book.pages.size();
    J result = {{"pages", pages},
                {"leaf_mm", l.leaf.json()},
                {"binding", l.binding},
                {"margin_mm", l.margin},
                {"gutter_mm", l.gutter}};
    if (mix) {
        result["stocks"] = mixed(j, l, book, output);
        result["requires_bundle"] = true;
    } else {
        result.update(l.meta());
        output.run(l, 0, pages);
    }
    require(!output.target || (output.target <= output.sheets && output.detail == "first"),
            "sheet requires detail=first and a number within 1.." + to_string(output.sheets));
    result.update({{"sheets", output.sheets},
                   {"pdf_pages", output.sheets * 2},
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
                       {"total_pdf_pages", 2 * (output.sheets + inserts)},
                       {"assembled_leaves", (pages + 1) / 2 + inserts},
                       {"requires_bundle", mix || inserts > 0}});
    }
    if (!book.confirmed.empty())
        result["print_rules"] = book.confirmed;
    return result;
}
} // namespace mp
