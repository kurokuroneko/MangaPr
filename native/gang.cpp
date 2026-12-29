// SPDX-License-Identifier: AGPL-3.0-only
#include "media.hpp"
#include <deque>
#include <tuple>

namespace mp {
namespace {
constexpr double eps = 1e-7;
struct Area {
    double x, y, w, h;
};
struct Piece {
    int book, copy, batch, sheet;
    Size size;
    const J *item;
    const J *guides;
};
struct Placement {
    Piece piece;
    Area box;
    bool turn;
};
struct Parent {
    vector<Placement> placed;
    J cuts = arr();
    void vertical(double x, const Area &a) { cuts.push_back({x, a.y, x, a.y + a.h}); }
    void horizontal(double y, const Area &a) { cuts.push_back({a.x, y, a.x + a.w, y}); }
};
struct Group {
    J stock;
    map<int, deque<Piece>> queues;
};
using Queue = map<int, deque<Piece>>;

enum class Strategy { tight, upright, grid };

// Replay a bounded tree of alternative placements only on a stock shortage.
// Each bit picks the runner-up at one branching point, across all supplies.
struct Search {
    Strategy strategy;
    unsigned alternatives = 0;
    bool rotates() const { return strategy != Strategy::upright; }
    bool takeSecond() {
        bool result = alternatives & 1;
        alternatives >>= 1;
        return result;
    }
};

// A cut separates two rectangles completely. Later cuts only span the remaining
// rectangle, so no cut through a small leaf can sever a neighbouring spine.
vector<Parent> pack(Queue &pending, Size paper, double edge, double gap, Search &search,
                    bool preferMix, bool splitVertical, int limit, const map<int, int> &options) {
    vector<Parent> result;
    while (!pending.empty() && int(result.size()) < limit) {
        auto &sheet = result.emplace_back();
        Area base{edge, edge, paper.w - 2 * edge, paper.h - 2 * edge};
        if (edge > eps) {
            sheet.vertical(edge, {0, 0, paper.w, paper.h});
            sheet.vertical(paper.w - edge, {0, 0, paper.w, paper.h});
            sheet.horizontal(edge, {edge, 0, base.w, paper.h});
            sheet.horizontal(paper.h - edge, {edge, 0, base.w, paper.h});
        }
        vector<Area> free{base};
        set<int> used;
        while (!free.empty() && !pending.empty()) {
            Area a = free.back();
            free.pop_back();
            struct Choice {
                int id = 0;
                bool turn = false;
                tuple<int, bool, double, double, double, double> score{};
            } best, second;
            for (auto &[book, q] : pending) {
                auto [w, h] = q.front().size;
                const int orientations = search.rotates() && w != h ? 2 : 1;
                for (int r = 0; r < orientations; ++r, swap(w, h)) {
                    if (w > a.w + eps || h > a.h + eps)
                        continue;
                    double capacity = 0;
                    if (search.strategy == Strategy::grid)
                        capacity = floor((a.w + gap + eps) / (w + gap)) *
                                   floor((a.h + gap + eps) / (h + gap));
                    auto score = make_tuple(options.empty() ? 0 : -options.at(book),
                                            preferMix && !used.contains(q.front().book), w * h,
                                            capacity, -min(a.w - w, a.h - h), splitVertical ? h : w);
                    if (!best.id || score > best.score) {
                        second = best;
                        best = {book, bool(r), score};
                    } else if (!second.id || score > second.score)
                        second = {book, bool(r), score};
                }
            }
            if (!best.id)
                continue;
            const auto &choice = second.id && search.takeSecond() ? second : best;
            int selected = choice.id;
            bool turn = choice.turn;
            auto &q = pending.at(selected);
            auto piece = q.front();
            q.pop_front();
            if (q.empty())
                pending.erase(selected);
            used.insert(piece.book);
            auto [w, h] = piece.size;
            if (turn)
                swap(w, h);
            sheet.placed.push_back({piece, {a.x, a.y, w, h}, turn});
            auto splitX = [&] {
                if (a.w > w + eps) {
                    sheet.vertical(a.x + w, a);
                    if (a.w > w + gap + eps) {
                        if (gap > eps)
                            sheet.vertical(a.x + w + gap, a);
                        free.push_back({a.x + w + gap, a.y, a.w - w - gap, a.h});
                    }
                    a.w = w;
                }
            };
            auto splitY = [&] {
                if (a.h > h + eps) {
                    sheet.horizontal(a.y + h, a);
                    if (a.h > h + gap + eps) {
                        if (gap > eps)
                            sheet.horizontal(a.y + h + gap, a);
                        free.push_back({a.x, a.y + h + gap, a.w, a.h - h - gap});
                    }
                    a.h = h;
                }
            };
            if (splitVertical) {
                splitX();
                splitY();
            } else {
                splitY();
                splitX();
            }
        }
        if (sheet.placed.empty()) {
            result.pop_back();
            break;
        }
    }
    return result;
}

auto cost(const vector<Parent> &sheets) {
    int mixed = 0, cuts = 0;
    for (const auto &s : sheets) {
        cuts += s.cuts.size();
        if (any_of(s.placed.begin(), s.placed.end(),
                   [&](const Placement &p) { return p.piece.book != s.placed.front().piece.book; }))
            ++mixed;
    }
    return make_tuple(sheets.size(), -mixed, cuts);
}

// The inner plan always uses a left-right flip. Undo that reflection before
// applying the front placement and reflecting about the physical duplex axis.
J place(const Placement &slot, Size paper, bool lr) {
    const auto &[p, box, turn] = slot;
    auto [x, y, w, h] = box;
    J front = turn ? J{0, 1, -1, 0, x + w, y} : J{1, 0, 0, 1, x, y};
    J back;
    if (lr)
        back = turn ? J{0, -1, 1, 0, paper.w - x - w, y + h} : J{1, 0, 0, 1, paper.w - x - w, y};
    else
        back = turn ? J{0, 1, -1, 0, x + w, paper.h - y - h} : J{-1, 0, 0, -1, x + w, paper.h - y};
    return {{"book", p.book},
            {"copy", p.copy},
            {"batch", p.batch},
            {"book_sheet", p.sheet},
            {"box_mm", {x, y, x + w, y + h}},
            {"rotation", turn ? 90 : 0},
            {"front_matrix", front},
            {"back_matrix", back},
            {"front", p.item->at("front")},
            {"back", p.item->at("back")},
            {"guides_mm", p.guides ? *p.guides : arr()}};
}

void prepare(J &spec, int book, int n, J &local, J &result, map<string, Group> &groups, Size parent,
             int &units, const J &inventory) {
    const auto mode = str(spec, "imposition");
    int rows = mode == "signature" || mode == "cut-stack" ? 1 : 2;
    int cols = mode == "mini-zine" ? 4 : mode == "cut-stack" ? 1 : 2;
    Size tile{cols * spec["leaf_mm"][0].get<double>(), rows * spec["leaf_mm"][1].get<double>()};
    const int copies = spec["copies"];
    const auto defaultMode = str(spec, "mode");
    // Sheet sizes on special media name the actual parent. Normalize the inner
    // plan to one indivisible unit so another book can share the unused area.
    map<int, Size> dedicated;
    set<int> separate;
    for (auto &s : spec["specials"])
        if (s["kind"] != "spread") {
            separate.insert(integer(s, "source"));
            separate.insert(integer(s, "back"));
            if (!s.contains("paper") || s["paper"].is_null())
                s["paper"] = parent.json();
            if (!s.contains("flip") || s["flip"].is_null())
                s["flip"] = result["flip"];
        }
    for (auto &r : spec["print_rules"]) {
        int id = r["source"];
        if (!separate.contains(id) && r.contains("paper") && !r["paper"].is_null()) {
            dedicated[id] = dimensions(r["paper"]);
            r["paper"] = tile.json();
        }
    }
    spec.update({{"command", "plan"},
                 {"paper", tile.json()},
                 {"flip", tile.w <= tile.h ? "long" : "short"},
                 {"rows", rows},
                 {"cols", cols},
                 {"copy_grid", {1, 1}},
                 {"detail", "all"}});
    spec["animation"] = mode == "signature";
    // Let the normal book planner resolve reservations against both faces,
    // including spread halves and nested sheets. Count only parent sheets later.
    IDs reserved{0};
    for (size_t i = 0; i < inventory.size(); ++i) {
        auto supply = inventory.at(i);
        if (integer(supply, "book") != book)
            continue;
        if (reserved.size() == 1)
            spec["stocks"] = J::array({J{{"paper", tile.json()}}});
        supply["paper"] = tile.json();
        for (auto key : {"flip", "orientation", "sheets", "book"})
            supply.erase(key);
        spec["stocks"].push_back(std::move(supply));
        reserved.push_back(i + 1);
    }
    local = plan(spec, n);
    auto &inserts = result["inserts"];
    int extras = local.contains("inserts") ? local.at("inserts").size() : 0;
    units += copies * (integer(local, "sheets") + extras);
    require(units <= 10000, "gang job exceeds 10000 pieces");
    J info = {{"id", book},
              {"label", str(spec, "label")},
              {"copies", copies},
              {"source_pages", n},
              {"imposition", mode},
              {"binding", spec["binding"]},
              {"leaf_mm", spec["leaf_mm"]},
              {"tile_mm", tile.json()},
              {"sheets", local["sheets"]},
              {"pages", local["pages"]},
              {"padding", local["padding"]},
              {"estimated_stack_mm", local["estimated_stack_mm"]},
              {"batches", arr()}};
    for (const auto &b : local["batches"]) {
        J batch = b;
        batch.erase("items");
        batch.erase("stock_id");
        info["batches"].push_back(std::move(batch));
    }
    const auto &guide =
        local.contains("stocks") && !local["stocks"].empty() ? local["stocks"][0] : local;
    if (guide.contains("fold_steps")) {
        info["fold_steps"] = guide["fold_steps"];
        for (auto &step : info["fold_steps"])
            step.erase("frames");
    }
    if (local.contains("center_blank_after"))
        info["center_blank_after"] = local["center_blank_after"];
    result["books"].push_back(std::move(info));
    for (int copy = 1; copy <= copies; ++copy) {
        for (const auto &batch : local["batches"])
            for (const auto &item : batch["items"]) {
                int stock = stockId(batch, item);
                const auto &s = stock ? local.at("stocks").at(stock - 1) : local;
                Size paper = parent;
                bool specific = false;
                for (auto face : {"front", "back"})
                    for (auto &cell : item[face]) {
                        int id = integer(cell, "source");
                        if (dedicated.contains(id)) {
                            const auto sz = dedicated.at(id);
                            require(!specific || (sz.w == paper.w && sz.h == paper.h),
                                    "conflicting parent paper on one folded sheet");
                            paper = sz;
                            specific = true;
                        }
                    }
                string ink = str(s, "mode", "default");
                if (ink == "default")
                    ink = defaultMode;
                J key = {{"paper_mm", paper.json()},
                         {"paper_profile", s["paper_profile"]},
                         {"gsm", s["gsm"]},
                         {"thickness_mm", s["thickness_mm"]},
                         {"media", specific ? str(s, "label") : ""},
                         {"mode", ink},
                         {"sides", integer(local, "sides", 2)},
                         {"flip", result["flip"]}};
                if (!inventory.empty() && !specific) {
                    int base = integer(s, "shared_supply", stock);
                    int pin = base > 0 && base <= int(reserved.size()) ? reserved[base - 1] : 0;
                    key["supply_id"] = pin;
                    key["profile_required"] = !str(spec, "paper_profile").empty();
                }
                auto &g = groups[key.dump()];
                g.stock = key;
                g.queues[book].push_back({book, copy, batch["batch"], item["sheet"], tile, &item,
                                          s.contains("guides_mm") ? &s.at("guides_mm") : nullptr});
            }
        if (extras)
            for (auto insert : local["inserts"]) {
                insert["book"] = book;
                insert["copy"] = copy;
                if (!insert.contains("mode"))
                    insert["mode"] = defaultMode;
                insert["file"] = partName("insert", inserts.size() + 1);
                inserts.push_back(std::move(insert));
            }
    }
}
struct Run {
    J stock;
    vector<Parent> pages;
};

struct Candidate {
    vector<Run> runs;
    IDs used;
    int missing = 0, book = 0;
    Size tile{};
    auto score() const {
        int sheets = 0, mixed = 0, cuts = 0;
        for (auto &run : runs) {
            auto [count, share, lines] = cost(run.pages);
            sheets += count;
            mixed += share;
            cuts += lines;
        }
        return make_tuple(missing, sheets, mixed, cuts);
    }
};

bool fits(Size piece, Size paper, double edge, bool rotate) {
    double w = paper.w - 2 * edge + eps, h = paper.h - 2 * edge + eps;
    return (piece.w <= w && piece.h <= h) || (rotate && piece.h <= w && piece.w <= h);
}

// Try the supplies in the user's order. The scarce-first pass protects books
// that cannot use later, smaller sheets. All output modes draw from one counter.
Candidate allocate(const map<string, Group> &groups, const J &supplies, const J &inventory,
                   double edge, double gap, Search search, bool mix, bool vertical, bool scarce) {
    const bool rotate = search.rotates();
    Candidate out;
    out.used.resize(supplies.size());
    struct Work {
        const J *stock;
        Queue pending;
        map<int, int> options;
    };
    vector<Work> tasks;
    auto accepts = [](const J &s, const J &raw, int id) {
        int pin = integer(s, "supply_id");
        if (pin || integer(raw, "book"))
            return pin == id;
        return !s.at("profile_required").get<bool>() || str(raw, "paper_profile").empty() ||
               s["paper_profile"] == raw.at("paper_profile");
    };
    for (auto &[key, g] : groups) {
        if (!g.stock.contains("supply_id"))
            continue;
        Work task{&g.stock, g.queues, {}};
        for (auto &[book, q] : task.pending) {
            int count = 0;
            for (size_t i = 0; i < supplies.size(); ++i)
                if (accepts(g.stock, inventory[i], i + 1) &&
                    fits(q.front().size, dimensions(supplies[i]["paper_mm"]), edge, rotate))
                    ++count;
            task.options[book] = count;
        }
        tasks.push_back(std::move(task));
    }
    for (size_t i = 0; i < supplies.size(); ++i) {
        const auto &s = supplies[i], &raw = inventory[i];
        Size paper = dimensions(s["paper_mm"]);
        // Effective paper/ink can coincide only on this supply (for example
        // a color stock and an explicit color rule). Merge them before packing,
        // then return all unused pieces to their original queues.
        struct Pool {
            J stock;
            Queue pending;
            map<int, int> options;
            int choices = 101;
            double largest = 0;
        };
        map<string, Pool> pools;
        for (size_t k = 0; k < tasks.size(); ++k) {
            auto &t = tasks[k];
            if (t.pending.empty() || !accepts(*t.stock, raw, i + 1))
                continue;
            J stock = *t.stock;
            stock.erase("profile_required");
            if (!integer(stock, "supply_id"))
                stock.update(paperSettings(raw, stock));
            stock["supply_id"] = i + 1;
            stock["media"] = s["label"];
            stock["paper_mm"] = s["paper_mm"];
            stock["flip"] = s["flip"];
            if (stock["mode"] == "default")
                stock["mode"] = raw["mode"];
            auto &pool = pools[stock.dump()];
            pool.stock = std::move(stock);
            for (auto &[book, q] : t.pending) {
                auto tile = q.front().size;
                if (!fits(tile, paper, edge, rotate))
                    continue;
                int origin = int(k) * 32 + book;
                pool.choices = min(pool.choices, t.options.at(book));
                pool.largest = max(pool.largest, tile.w * tile.h);
                pool.options[origin] = t.options.at(book);
                pool.pending[origin].swap(q);
            }
        }
        vector<Pool *> order;
        for (auto &[key, pool] : pools)
            if (pool.largest)
                order.push_back(&pool);
        stable_sort(order.begin(), order.end(), [scarce](const Pool *a, const Pool *b) {
            if (scarce && a->choices != b->choices)
                return a->choices < b->choices;
            return a->largest > b->largest;
        });
        for (auto *pool : order) {
            int limit = integer(s, "available", 10000) - out.used[i];
            static const map<int, int> any;
            auto pages = pack(pool->pending, paper, edge, gap, search, mix, vertical, limit,
                              scarce ? pool->options : any);
            for (auto &[origin, q] : pool->pending)
                tasks.at((origin - 1) / 32).pending.at(q.front().book).swap(q);
            if (!pages.empty()) {
                out.used[i] += pages.size();
                out.runs.push_back({std::move(pool->stock), std::move(pages)});
            }
        }
        for (auto &t : tasks)
            erase_if(t.pending, [](const auto &q) { return q.second.empty(); });
    }
    for (auto &t : tasks)
        for (auto &[book, q] : t.pending) {
            out.missing += q.size();
            out.book = book;
            out.tile = q.front().size;
        }
    return out;
}
} // namespace

J gangRequest(const J &j) {
    Size paper = dimensions(j["paper"], str(j, "orientation"));
    double edge = j["edge_mm"], gap = j["gap_mm"], margin = 1200.;
    bool rotate = j["rotate"];
    J p = {{"books", arr()},  {"items", arr()}, {"stocks", arr()},  {"inserts", arr()},
           {"edge_mm", edge}, {"gap_mm", gap},  {"flip", j["flip"]}};
    const J empty = arr();
    const auto &inventory =
        j.contains("stocks") && !j.at("stocks").is_null() ? j.at("stocks") : empty;
    J supplies = arr();
    for (const auto &raw : inventory) {
        int book = integer(raw, "book");
        require((book > 0) == (raw.contains("sources") && !raw["sources"].is_null()) &&
                    book <= int(j["books"].size()),
                "reserved stock requires sources and a valid book number");
        auto size = dimensions(raw["paper"], str(raw, "orientation"));
        supplies.push_back({{"id", supplies.size() + 1},
                            {"paper_mm", size.json()},
                            {"label", str(raw, "label")},
                            {"flip", str(raw, "flip", str(j, "flip"))},
                            {"available", raw.contains("sheets") ? raw["sheets"] : J(nullptr)}});
    }
    vector<J> plans(j["books"].size());
    vector<unique_ptr<Source>> sources(plans.size());
    map<string, Group> groups;
    int units = 0;
    for (int i = 0; i < int(plans.size()); ++i) {
        J spec = j.at("books")[i];
        try {
            int n = integer(spec, "pages");
            auto input = str(spec, "input");
            require((n > 0) == input.empty(), "provide exactly one of input or pages");
            if (!input.empty()) {
                sources[i] = make_unique<Source>(input);
                n = sources[i]->files.size();
            }
            margin = min(margin, spec["margin_mm"].get<double>());
            prepare(spec, i + 1, n, plans[i], p, groups, paper, units, inventory);
        } catch (const Failure &e) {
            throw Failure("book " + to_string(i + 1) + ": " + e.what(), e.code, e.status);
        }
    }
    int sheets = 0, pdfPages = 0;
    double area = 0, filled = 0;
    vector<Run> runs;
    // Include every unrotated candidate even when rotation is allowed.
    vector<Strategy> strategies{Strategy::upright};
    if (rotate)
        strategies = {Strategy::tight, Strategy::grid, Strategy::upright};
    if (!supplies.empty()) {
        Candidate best;
        bool first = true, uprightFits = false;
        auto trial = [&](Search search, bool mix, bool vertical, bool scarce) {
            auto attempt = allocate(groups, supplies, inventory, edge, gap, search, mix,
                                    vertical, scarce);
            if (!search.rotates() && !attempt.missing)
                uprightFits = true;
            if (first || attempt.score() < best.score())
                best = std::move(attempt);
            first = false;
        };
        for (auto strategy : strategies)
            for (bool scarce : {true, false})
                for (bool mix : {true, false})
                    for (bool vertical : {true, false})
                        trial({strategy}, mix, vertical, scarce);
        // Keep preview latency bounded. Larger jobs retry just the first choice.
        if (!uprightFits) {
            const unsigned limit = units <= 128 && supplies.size() <= 12 ? 16 : 2;
            const bool retryRotations = best.missing != 0;
            for (auto strategy : strategies) {
                if (!retryRotations && strategy != Strategy::upright)
                    continue;
                for (unsigned mask = 1; mask < limit; ++mask)
                    for (bool vertical : {true, false})
                        trial({strategy, mask}, false, vertical, true);
            }
        }
        if (best.missing)
            throw Failure("insufficient compatible stock for book " + to_string(best.book) + " (" +
                          num(best.tile.w) + " x " + num(best.tile.h) +
                          " mm), unplaced pieces: " + to_string(best.missing));
        for (size_t i = 0; i < supplies.size(); ++i) {
            auto &s = supplies[i];
            s["consumed"] = best.used[i];
            s["remaining"] =
                s["available"].is_null() ? J(nullptr) : J(integer(s, "available") - best.used[i]);
        }
        p["supplies"] = std::move(supplies);
        runs = std::move(best.runs);
    }
    for (auto &[key, group] : groups) {
        auto &s = group.stock;
        if (s.contains("supply_id"))
            continue;
        Size size = dimensions(s["paper_mm"]);
        vector<Parent> best;
        for (auto strategy : strategies)
            for (bool mix : {true, false})
                for (bool vertical : {true, false}) {
                    auto pending = group.queues;
                    Search search{strategy};
                    auto next = pack(pending, size, edge, gap, search, mix, vertical, 10000, {});
                    if (!pending.empty()) {
                        if (rotate && !search.rotates())
                            continue;
                        const auto &piece = pending.begin()->second.front();
                        throw Failure("book " + to_string(piece.book) + ": unfolded size " +
                                      num(piece.size.w) + " x " + num(piece.size.h) +
                                      " mm does not fit " + num(size.w - 2 * edge) + " x " +
                                      num(size.h - 2 * edge) + " mm usable paper");
                    }
                    if (best.empty() || cost(next) < cost(best))
                        best = std::move(next);
                }
        runs.push_back({std::move(s), std::move(best)});
    }
    for (auto &[s, best] : runs) {
        Size size = dimensions(s["paper_mm"]);
        int id = p["stocks"].size() + 1, fileSheet = 0;
        bool lr = (s["flip"] == "long") == (size.w <= size.h);
        s.update({{"file", partName("gang", id)},
                  {"id", id},
                  {"sheets", best.size()},
                  {"axis", lr ? "left-right" : "top-bottom"},
                  {"offset_mm", {edge, edge}}});
        for (auto &sheet : best) {
            J pieces = arr();
            for (auto &slot : sheet.placed) {
                pieces.push_back(place(slot, size, lr));
                filled += slot.box.w * slot.box.h;
            }
            area += size.w * size.h;
            p["items"].push_back({{"sheet", ++sheets},
                                  {"stock_id", id},
                                  {"file_sheet", ++fileSheet},
                                  {"pieces", std::move(pieces)},
                                  {"cuts_mm", std::move(sheet.cuts)}});
            pdfPages += integer(s, "sides");
        }
        p["stocks"].push_back(std::move(s));
    }
    if (p.contains("supplies"))
        gangThickness(j, p);
    p["margin_mm"] = margin;
    p["sheets"] = sheets;
    p["total_sheets"] = sheets + p["inserts"].size();
    p["pdf_pages"] = pdfPages;
    p["total_pdf_pages"] = pdfPages + 2 * p["inserts"].size();
    p["utilization"] = area ? round(1e6 * filled / area) / 1e6 : 0.;
    if (j.contains("printer") && !j["printer"].empty()) {
        applyCalibrations(j["printer"], p);
        p["compatibility"] = checkPrinter(j["printer"], p);
    }
    p["requires_bundle"] =
        p["stocks"].size() != 1 || !p["inserts"].empty() || p.value("manual_bundle", false);
    if (j.contains("subset"))
        p["subset"] = selectSheets(p, j.at("subset"));
    if (j.contains("output"))
        save(j, p, nullptr, &sources);
    return p;
}
} // namespace mp
