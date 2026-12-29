// SPDX-License-Identifier: AGPL-3.0-only
#include "media.hpp"
#include <random>
namespace mp {
namespace {
double val(const J &a, int i) { return a.at(i).get<double>(); }
struct Rect {
    double x, y, r, b;
    Rect(const J &a) : x(val(a, 0)), y(val(a, 1)), r(val(a, 2)), b(val(a, 3)) {}
    double width() const { return r - x; }
    double height() const { return b - y; }
};
struct Writer {
    Source *src;
    Document doc;
    std::map<Source *, Graft> maps;
    Writer(Source *s) : src(s), doc(MU(pdf_create_document(ctx))) {
    }
    pdf_graft_map *graft() {
        auto &map=maps[src];
        if (!map) map.reset(MU(pdf_new_graft_map(ctx,doc.get())));
        return map.get();
    }
    void write(const fs::path &path) {
        pdf_write_options options = pdf_default_write_options;
        options.do_compress = 1;
        auto name = utf8(path);
        ACTION(pdf_save_document(ctx, doc.get(), name.c_str(), &options));
        Document check(MU(pdf_open_document(ctx, name.c_str())));
        if (MU(pdf_count_pages(ctx, check.get())) != MU(pdf_count_pages(ctx, doc.get())))
            ioerror("PDF page count mismatch");
    }
};
struct Canvas {
    Writer &out;
    double w, h;
    Obj resources;
    int nextObject = 0;
    pdf_obj *objects;
    ostringstream data;
    Canvas(Writer &writer, const J &size)
        : out(writer), w(val(size, 0)), h(val(size, 1)),
          resources(MU(pdf_new_dict(ctx, out.doc.get(), 2))) {
        data << fixed << setprecision(7);
        objects = MU(pdf_dict_put_dict(ctx, resources.get(), PDF_NAME(XObject), 4));
        if (!out.src)
            font();
    }
    void font() {
        if (!MU(pdf_dict_get(ctx, resources.get(), PDF_NAME(Font)))) {
            auto fonts = MU(pdf_dict_put_dict(ctx, resources.get(), PDF_NAME(Font), 1));
            Obj font(MU(pdf_new_dict(ctx, out.doc.get(), 3)));
            ACTION(pdf_dict_put_name(ctx, font.get(), PDF_NAME(Type), "Font"));
            ACTION(pdf_dict_put_name(ctx, font.get(), PDF_NAME(Subtype), "Type1"));
            ACTION(pdf_dict_put_name(ctx, font.get(), PDF_NAME(BaseFont), "Helvetica-Bold"));
            ACTION(pdf_dict_puts(ctx, fonts, "F", font.get()));
        }
    }
    void line(double x, double y, double r, double b, string dash = "[]", double weight = .5) {
        data << "q 0.4 G " << weight << " w " << dash << " 0 d " << x * PT << " " << (h - y) * PT
             << " m " << r * PT << " " << (h - b) * PT << " l S Q\n";
    }
    // Convert the CLI's top-left mm affine into PDF's bottom-left point space.
    void matrix(const J &m) {
        data << val(m, 0) << " " << -val(m, 1) << " " << -val(m, 2) << " " << val(m, 3) << " "
             << (val(m, 4) + h * val(m, 2)) * PT << " " << (h * (1 - val(m, 3)) - val(m, 5)) * PT
             << " cm\n";
    }
    void label(string text, double x, double y, double mm) {
        mm = min(mm, (w - 4) / (.68 * text.size()));
        data << "BT /F " << mm * PT << " Tf 1 0 0 1 " << (x - text.size() * mm * .28) * PT << " "
             << (h - y) * PT << " Tm (" << text << ") Tj ET\n";
    }
    void identify(const J &plan, int number, bool back) {
        if (!plan.contains("subset") || !plan["subset"].contains("marked_faces"))
            return;
        const auto &marks = plan.at("subset").at("items").at(number - 1).at("marks");
        const string face = back ? "back" : "front";
        if (!marks.contains(face))
            return;
        font();
        const auto &mark = marks.at(face);
        Rect area(mark.at("box_mm"));
        // Clip to the actual waste rectangle. The arrow points toward the
        // nominal top of this face, even for vertical text or rotated backs.
        data << "q 0 g 0 G " << area.x * PT << " " << (h - area.b) * PT << " " << area.width() * PT
             << " " << area.height() * PT << " re W n ";
        double x = area.x + 1.8, y = area.y + 1.8;
        line(x, y + 1.25, x, y - 1.25, "[]", .7);
        for (double sign : {-1., 1.})
            line(x, y - 1.25, x + sign * .95, y - .15, "[]", .7);
        data << "BT /F " << 2.05 * PT << " Tf ";
        if (mark["vertical"] == true)
            data << "0 -1 1 0 " << (area.x + 1.05) * PT << " " << (h - area.y - 4) * PT;
        else
            data << "1 0 0 1 " << (area.x + 4) * PT << " " << (h - area.y - 2.55) * PT;
        data << " Tm (" << str(mark, "text") << ") Tj ET Q\n";
    }
    void marks(const J &cuts) {
        for (double x : cuts.at("x"))
            line(x, 0, x, h, "[3 3]", .4);
        for (double y : cuts.at("y"))
            line(0, y, w, y, "[3 3]", .4);
    }
    void trim(const J &spec) {
        Rect t(spec["trim_box_mm"]);
        auto tick = [&](bool vertical, double v, bool fold = false) {
            double gap = vertical ? t.y : t.x;
            if (gap < 1)
                return;
            auto dash = fold ? "[2 2]" : "[]";
            double length = min(5., gap - .5);
            for (int sign : {-1, 1}) {
                double edge = vertical ? (sign < 0 ? t.y : t.b) : (sign < 0 ? t.x : t.r);
                double u = edge + sign * .5, z = edge + sign * (.5 + length);
                if (vertical)
                    line(v, u, v, z, dash);
                else
                    line(u, v, z, v, dash);
            }
        };
        tick(true, t.x);
        tick(true, t.r);
        tick(false, t.y);
        tick(false, t.b);
        for (auto &fold : spec["folds"])
            tick(fold["axis"] == "x", fold["at_mm"], true);
        if (!spec["relief_box_mm"].is_null()) {
            Rect box(spec["relief_box_mm"]);
            double x = spec["binding"] == "right" ? box.x : box.r;
            line(x, box.b, x, box.y);
            line(box.x, box.y, box.r, box.y);
        }
    }
    void number(const J &cell, int sheet, bool back, string axis) {
        Rect box(cell["box_mm"]);
        double s = min({box.width(), box.height(), 300 / PT});
        double cx = (box.x + box.r) / 2, cy = (box.y + box.b) / 2;
        int sign = integer(cell, "rotation") ? -1 : 1;
        auto mark = [&](double a, double b, double c, double d) {
            line(cx + sign * a * s, cy + sign * b * s, cx + sign * c * s, cy + sign * d * s);
        };
        mark(0, -.14, 0, -.25);
        for (int dir : {-1, 1}) {
            mark(0, -.25, dir * .04, -.19);
            mark(dir * .32 - .015, 0, dir * .32 + .015, 0);
            mark(dir * .32, -.015, dir * .32, .015);
        }
        auto text = [&](string t, double font, double y) {
            double scale = s * PT * font;
            data << "BT /F " << scale << " Tf " << sign << " 0 0 " << sign << " "
                 << cx * PT - sign * scale * .28 * t.size() << " " << (h - cy - sign * y * s) * PT
                 << " Tm (" << t << ") Tj ET\n";
        };
        string half = str(cell, "half");
        text(cell["source"].dump() + (half.empty()     ? ""
                                      : half == "left" ? "L"
                                                       : "R"),
             half.empty() ? .18 : .15, .07);
        int pile = integer(cell, "pile", 1);
        text("S" + to_string(sheet) + (back ? "  BACK" : "  FRONT") + "  #" +
                 (pile < 10 ? "0" : "") + to_string(pile),
             .04, .17);
        text(axis == "simplex"      ? "PRINT ONE SIDE"
             : axis == "left-right" ? "FLIP L/R"
                                    : "FLIP T/B",
             .036, .235);
        if (cell.contains("copy"))
            text((cell.contains("book") ? "BOOK " + cell["book"].dump() + "  " : "") +
                     "COPY " + cell["copy"].dump(), .036, .295);
    }
    // PDF pages are grafted as Form XObjects. Only the clipping rectangle changes
    // for a spread, so the text, fonts and vector art stay in the original PDF space.
    void place(const J &cell, int sheet, bool back, const string &axis) {
        int id = integer(cell, "source");
        if (!id)
            return;
        if (!out.src) {
            number(cell, sheet, back, axis);
            return;
        }
        Sample s = out.src->load(id);
        Obj object;
        fz_matrix base;
        if (s.page) {
            auto contents = MU(pdf_page_contents(ctx, s.page.get()));
            if (!contents)
                return;
            Stream input(MU(pdf_open_contents_stream(ctx, out.src->pdf.get(), contents)));
            if (!input)
                return;
            Buffer stream(MU(fz_read_all(ctx, input.get(), 0)));
            auto original = MU(pdf_page_resources(ctx, s.page.get()));
            Obj res(original ? MU(pdf_graft_mapped_object(ctx, out.graft(), original))
                             : MU(pdf_new_dict(ctx, out.doc.get(), 1)));
            fz_rect box;
            ACTION(pdf_page_transform(ctx, s.page.get(), &box, &base));
            object.reset(
                MU(pdf_new_xobject(ctx, out.doc.get(), box, fz_identity, res.get(), stream.get())));
        } else {
            object.reset(MU(pdf_add_image(ctx, out.doc.get(), s.img.get())));
            auto orient = MU(fz_image_orientation_matrix(ctx, s.img.get()));
            base = fz_concat(fz_make_matrix(1, 0, 0, -1, 0, 1),
                             fz_concat(orient, fz_scale(s.size.w, s.size.h)));
        }
        string key = "S" + to_string(++nextObject);
        ACTION(pdf_dict_puts(ctx, objects, key.c_str(), object.get()));
        Rect box(cell["box_mm"]);
        double sw = s.size.w, sh = s.size.h, cut = 0, width = sw, offset = 0;
        bool half = cell.contains("half"), left = str(cell, "half") == "left",
             turned = integer(cell, "rotation") != 0;
        if (half) {
            cut = sw * cell["split"].get<double>();
            if (s.img)
                cut = nearbyint(cut);
            require(cut > 0 && cut < sw, "split leaves an empty half");
            if (!left)
                offset = cut;
            width = left ? cut : sw - cut;
        }
        double scale = min(box.width() / (half ? max(cut, sw - cut) : sw), box.height() / sh);
        double rw = scale * width, rh = scale * sh;
        double x = half ? (left != turned ? box.r - rw : box.x) : box.x + (box.width() - rw) / 2;
        double y = box.y + (box.height() - rh) / 2;
        double signedScale = (turned ? -scale : scale) * PT;
        auto dest = fz_make_matrix(signedScale, 0, 0, -signedScale,
                                   (x + (turned ? rw : 0)) * PT - offset * signedScale,
                                   (h - y - (turned ? rh : 0)) * PT);
        auto m = fz_concat(base, dest);
        data << "q " << x * PT << " " << (h - y - rh) * PT << " " << rw * PT << " " << rh * PT
             << " re W n " << m.a << " " << m.b << " " << m.c << " " << m.d << " " << m.e << " "
             << m.f << " cm /" << key << " Do Q\n";
    }
    void finish(const J *insert = nullptr) {
        Buffer content = buffer(data.str());
        auto pageBox = fz_make_rect(0, 0, w * PT, h * PT);
        Obj page(MU(pdf_add_page(ctx, out.doc.get(), pageBox, 0, resources.get(), content.get())));
        if (insert) {
            Rect t(insert->at("trim_box_mm"));
            auto trimBox = fz_make_rect(t.x * PT, (h - t.b) * PT, t.r * PT, (h - t.y) * PT);
            ACTION(pdf_dict_put_rect(ctx, page.get(), PDF_NAME(TrimBox), trimBox));
        }
        ACTION(pdf_insert_page(ctx, out.doc.get(), -1, page.get()));
    }
};
void testPDF(const J &info, string test, const fs::path &path) {
    Writer writer(nullptr);
    const auto &size = info["entry"]["paper_mm"];
    const double w = val(size, 0), h = val(size, 1), cx = w / 2, cy = h / 2,
                 unit = min({w / 20, h / 20, 6.});
    const int pages = test == "feed" ? 4 : test == "area" || test == "guide" ? 1 : 2;
    for (int i = 0; i < pages; ++i) {
        Canvas c(writer, size);
        auto arrow = [&]() {
            c.line(cx, cy - unit * 3, cx, cy - unit * 6, "[]", 1.2);
            for (double sign : {-1., 1.})
                c.line(cx, cy - unit * 6, cx + sign * unit, cy - unit * 5, "[]", 1.2);
        };
        if (test == "feed") {
            arrow();
            string face = i < 2 ? "F" : "B";
            c.label(face + to_string(i % 2 + 1), cx, cy + unit, unit * 4);
            c.label(i < 2 ? "PASS 1   FRONT" : "PASS 2   BACK", cx, cy + 3 * unit, unit * .85);
            c.label("100%    SINGLE SIDE    KEEP ORDER", cx, cy + 5 * unit, unit * .6);
        } else if (test == "area") {
            // Edge bars run to the media boundary. The first ink after clipping
            // indicates the unprintable margin even between labelled ticks.
            for (int side = 0; side < 4; ++side) {
                auto line = [&](double d, double p, double e, double q, double width) {
                    if (side == 0)
                        c.line(d, cy + p, e, cy + q, "[]", width);
                    if (side == 1)
                        c.line(cx + p, d, cx + q, e, "[]", width);
                    if (side == 2)
                        c.line(w - d, cy + p, w - e, cy + q, "[]", width);
                    if (side == 3)
                        c.line(cx + p, h - d, cx + q, h - e, "[]", width);
                };
                double limit = min(30., (side % 2 ? h : w) * .27);
                line(0, -unit / 2, limit, -unit / 2, unit * PT * .6);
                for (int d = 0; d <= limit; ++d)
                    line(d, 0, d, (d % 5 == 0 ? 1.4 : .7) * unit, .5);
            }
            c.label("TOP", cx, cy - unit * 3, unit);
            c.label("EDGE   1 mm   /   5 mm", cx, cy, unit * .83);
            c.label("100%   NO FIT", cx, cy + unit * 2, unit * .7);
            double ref = info["reference_mm"];
            c.line(cx - ref / 2, cy + unit * 3, cx + ref / 2, cy + unit * 3);
            c.label(num(ref) + " mm", cx, cy + unit * 4, unit * .55);
        } else if (test == "guide") {
            arrow();
            string turn = str(info["manual"], "reload");
            c.label("1   FRONT   /   SINGLE SIDED", cx, cy, unit * .87);
            c.label(turn == "lr"     ? "2   FLIP LEFT / RIGHT"
                    : turn == "tb"   ? "2   FLIP TOP / BOTTOM"
                    : turn == "keep" ? "2   KEEP STACK AS IS"
                                     : "2   ROTATE STACK 180",
                    cx, cy + unit * 2, unit * .87);
            c.label("3   BACK   /   SINGLE SIDED", cx, cy + unit * 4, unit * .87);
            c.label("100%   DO NOT REORDER OR OMIT BLANKS", cx, cy + unit * 6, unit * .57);
        } else {
            if (test == "verify")
                c.matrix(info[i ? "back_matrix" : "front_matrix"]);
            else if (i && info.contains("manual") && info["manual"]["rotate"] == true)
                c.matrix(J{-1, 0, 0, -1, w, h});
            double ref = info["reference_mm"];
            arrow();
            c.label(i ? "BACK   B" : "FRONT   F", cx, cy - unit * 2, unit);
            for (double x : {cx - ref / 2, cx, cx + ref / 2}) {
                for (double sign : {-1., 1.}) {
                    double from = i ? 0 : unit * .42, to = i ? unit * .39 : unit;
                    c.line(x + sign * from, cy, x + sign * to, cy, "[]", i ? 1 : .55);
                    c.line(x, cy + sign * from, x, cy + sign * to, "[]", i ? 1 : .55);
                }
            }
            c.label(num(ref) + " mm    +    TO    +", cx, cy + unit * 2.6, unit * .75);
            c.label(test == "verify" ? "VERIFY   100%" : "MEASURE   100%", cx, cy + unit * 4,
                    unit * .72);
        }
        c.finish();
    }
    writer.write(path);
}
bool manualPasses(const J &s) {
    return s.contains("calibration") && s["calibration"].contains("manual");
}
void writeBody(const J &plan, const J &stock, int id, const fs::path &path, Source *source,
               bool marks, int pass = -1, const J *selected = nullptr,
               const vector<const J *> *lookup = nullptr) {
    Writer writer(source);
    vector<const J *> sheets;
    if (selected) {
        // The subset manifest already includes calibrated back-pass order.
        for (int number : *selected)
            sheets.push_back(lookup->at(number));
    } else {
        for (const auto &batch : plan.at("batches"))
            for (const auto &sheet : batch["items"])
                if (stockId(batch, sheet) == id)
                    sheets.push_back(&sheet);
        if (pass == 1 && stock["calibration"]["manual"]["reverse"] == true)
            reverse(sheets.begin(), sheets.end());
    }
    for (auto ptr : sheets) {
        const auto &sheet = *ptr;
        for (bool back : {false, true}) {
            if ((pass >= 0 && back != bool(pass)) || (back && integer(plan, "sides", 2) == 1))
                continue;
            Canvas canvas(writer, stock["paper_mm"]);
            if (stock.contains("calibration"))
                canvas.matrix(stock["calibration"][back ? "back_matrix" : "front_matrix"]);
            for (auto &cell : sheet[back ? "back" : "front"])
                canvas.place(cell, sheet["sheet"], back, str(stock, "axis"));
            if (marks && !back) {
                canvas.marks(stock["cuts_mm"]);
                if (stock.contains("guides_mm")) {
                    for (const auto &guide : stock["guides_mm"]) {
                        auto &s = guide["segment"];
                        double x = s[0], y = s[1], u = s[2], v = s[3];
                        if (guide["kind"] == "slit") {
                            canvas.line(x, y, u, v, "[]", .45);
                            for (double edge : {x, u})
                                canvas.line(edge, y - 1, edge, y + 1, "[]", .45);
                        } else if (guide["kind"] == "fold") {
                            if (x == u)
                                for (double start : {y, v - 7})
                                    canvas.line(x, start, x, start + 7, "[1 2]", .45);
                            else
                                for (double start : {x, u - 7})
                                    canvas.line(start, y, start + 7, y, "[1 2]", .45);
                        }
                    }
                } else if (stock.contains("fold_mm")) {
                    double x = stock["fold_mm"];
                    for (double y : {0., canvas.h - 7})
                        canvas.line(x, y, x, y + 7, "[1 2]", .45);
                }
            }
            canvas.identify(plan,sheet["sheet"],back);
            canvas.finish();
        }
    }
    writer.write(path);
}
void writeInsert(const J &insert, const fs::path &path, Source *source, int pass = -1,
                 const J *plan = nullptr, int number = 0) {
    Writer writer(source);
    for (bool back : {false, true}) {
        if (pass >= 0 && back != bool(pass))
            continue;
        Canvas canvas(writer, insert["paper_mm"]);
        if (insert.contains("calibration"))
            canvas.matrix(insert["calibration"][back ? "back_matrix" : "front_matrix"]);
        canvas.place(insert[back ? "back" : "front"], 1, back, str(insert, "axis"));
        if (!back)
            canvas.trim(insert);
        if(plan)canvas.identify(*plan,number,back);
        canvas.finish(&insert);
    }
    writer.write(path);
}

string assembly(const J &p) {
    ostringstream text;
    const bool folded = p.contains("imposition");
    const int sides = integer(p, "sides", 2);
    text << "\xEF\xBB\xBF"
         << "MangaPr 装配单\n按实际大小 100% "
            "打印，每面一页，正文不跳过空白背面。以原纸正面左上角为坐标原点，单位 mm。\n"
         << (folded && p.contains("stocks") ? "按下方各纸型步骤处理，保留空白，按全卷纸号组装。\n"
             : p.contains("fold_steps") ? "按以下步骤处理每张纸，保留所有空白。按印张顺序组装。\n"
             : folded
                 ? "只裁外侧余边。每张正面朝外，对折后第 1 张包住第 2 "
                   "张，依次向内套。保留全部空白，按帖号配帖后装订。\n"
                 : "各批分别裁切，正面朝上，纸号小的在上。正面从左到右、从上到下依次取叠，按批号"
                   "从上到下合叠。\n")
         << "装订侧为" << (p["binding"] == "right" ? "右" : "左")
         << (folded ? "侧。折后尺寸 " : "侧。正文统一裁成 ") << val(p["leaf_mm"], 0) << " × "
         << val(p["leaf_mm"], 1) << " mm。\n"
         << "请在驱动中选择颜色模式，PDF 保留原稿颜色。指定页的另一面使用相同纸张和模式。\n";
    if (p.contains("copies"))
        text << "每张正文原纸 " << p["copy_grid"][0] << " 行 × " << p["copy_grid"][1]
             << " 列，共 " << p["copies"] << " 份。从正面左上逐行编号。先按份裁开，"
                "同一份按原纸号配齐，再分别装订。下列页号及厚度均按单本计算。\n";
    text << "装订处合计 " << p["paper_layers"] << " 层纸，估厚 " << p["estimated_stack_mm"]
         << " mm（不含胶、折痕及压实影响）。\n";
    auto thickness = [&](const J &s) {
        text << "，" << str(schema()["paper_profiles"].at(str(s, "paper_profile")), "name");
        if (!s["gsm"].is_null())
            text << " " << s["gsm"] << " g/m²";
        text << "，纸厚 " << s["thickness_mm"] << " mm";
    };
    if (p.contains("compatibility")) {
        text << "打印机检查（仅核对已填写的参数）  " << p["compatibility"]["conflicts"]
             << " 项不兼容，" << p["compatibility"]["warnings"] << " 项需确认。\n";
        for (const auto &item : p["compatibility"]["items"])
            for (const auto &issue : item["issues"])
                text << str(item, "file") << "  " << str(issue, "message") << "\n";
    }
    if (p.contains("fold_steps")) {
        for (auto &step : p["fold_steps"])
            text << str(step, "title") << "　" << str(step, "instruction") << "\n";
        for (auto &m : p["guides_mm"])
            text << (m["kind"] == "fold"   ? "折线"
                     : m["kind"] == "slit" ? "局部切口"
                                           : "裁线")
                 << " [x1,y1,x2,y2] mm " << m["segment"] << "\n";
    }
    if (p.contains("fold_mm"))
        text << "正文距原纸左边 " << p["fold_mm"] << " mm 为折线，不可裁开。\n";
    if (folded && p.contains("stocks")) {
        text << "先去除外侧余边。折线不可裁开。不同文件的纸张按末尾清单配回原位。\n";
    }
    if (folded) {
        if (!p.contains("signatures") && integer(p, "center_blank_after"))
            text << "正文 P" << p["center_blank_after"] << " 后为两面空白。\n";
    }
    auto paper = [&](const J &s) {
        text << val(s["paper_mm"], 0) << " × " << val(s["paper_mm"], 1) << " mm，";
        if (integer(s, "sides", 2) == 1)
            text << "单面打印，仅印插页文件第 1 页";
        else
            text << (s["flip"] == "long" ? "长边" : "短边") << "翻转";
        if (s.contains("mode"))
            text << "，"
                 << (s["mode"] == "color"  ? "彩印"
                     : s["mode"] == "mono" ? "黑白"
                                           : "驱动默认");
    };
    auto body = [&](const J &s) {
        if (!integer(s, "sheets"))
            return;
        if (manualPasses(s)) {
            const auto &m = s["calibration"]["manual"];
            text << str(m, "front_file") << " + " << str(m, "back_file") << "  "
                 << str(m, "instruction")
                 << " 每对文件整叠打印完再按正面顺序分批，勿在驱动中再次翻转或倒序。\n";
        } else
            text << str(s, "file", "body.pdf") << "  ";
        text << str(s, "label") << "  ";
        if (sides == 1)
            text << val(s["paper_mm"], 0) << " × " << val(s["paper_mm"], 1) << " mm，单面打印，"
                 << (s.value("mode", "default") == "color"  ? "彩印"
                     : s.value("mode", "default") == "mono" ? "黑白"
                                                            : "驱动默认");
        else if (manualPasses(s))
            text << s["paper_mm"] << " mm，手动双面，"
                 << (s.value("mode", "default") == "color"  ? "彩印"
                     : s.value("mode", "default") == "mono" ? "黑白"
                                                            : "驱动默认");
        else
            paper(s);
        thickness(s);
        text << "，共 " << s["sheets"] << " 张。\n";
        if (folded && p.contains("stocks")) {
            for (const auto &step : s["fold_steps"])
                text << str(step, "title") << "　" << str(step, "instruction") << "\n";
            for (const auto &guide : s["guides_mm"])
                text << (guide["kind"] == "fold"   ? "折线"
                         : guide["kind"] == "slit" ? "中缝"
                                                   : "裁线")
                     << " [x1,y1,x2,y2] mm " << guide["segment"] << "\n";
        }
        for (auto key : {"x", "y"})
            if (!s["cuts_mm"][key].empty()) {
                text << "裁线距" << (string(key) == "x" ? "左" : "上") << "（mm）";
                for (double v : s["cuts_mm"][key])
                    text << " " << v;
                text << "。\n";
            }
    };
    if (p.contains("stocks")) {
        for (auto &s : p["stocks"])
            body(s);
    } else
        body(p);
    for (auto &b : p["batches"]) {
        if (integer(b, "center_blank_after"))
            text << "第 " << b["batch"] << " 帖正文 P" << b["center_blank_after"]
                 << " 后中间留白两面。\n";
        if (folded && p.contains("stocks")) {
            text << "第 " << b["batch"] << (sides == 1 ? " 册" : " 帖") << "，正文 P" << b["first"]
                 << "–" << b["last"] << "，补白 " << b["padding"] << " 面。";
            if (b.contains("creep"))
                text << "最大内移 " << b["creep"]["max_shift_mm"] << " mm。";
            text << "\n";
            for (const auto &sheet : b["items"]) {
                const auto &s = p["stocks"].at(stockId(b, sheet) - 1);
                int number = sheet["file_sheet"];
                text << "  全卷第 " << sheet["sheet"] << " 张，帖内第 " << sheet["layer"]
                     << " 张　";
                if (manualPasses(s)) {
                    const auto &m = s["calibration"]["manual"];
                    text << str(m, "front_file") << " 第 " << sheet["pass_pages"][0] << " 面 + "
                         << str(m, "back_file") << " 第 " << sheet["pass_pages"][1] << " 面";
                } else {
                    text << str(s, "file") << " 第 " << number << " 张（PDF 第 "
                         << sides * (number - 1) + 1;
                    if (sides == 2)
                        text << "–" << sides * number;
                    text << " 面）";
                }
                text << "\n";
            }
            continue;
        }
        auto &first = b["items"].front();
        auto &last = b["items"].back();
        int a = integer(first, "file_sheet", first["sheet"]),
            z = integer(last, "file_sheet", last["sheet"]);
        string file = b.contains("stock_id")
                          ? str(p["stocks"].at(integer(b, "stock_id") - 1), "file")
                          : "body.pdf";
        const J &stock = b.contains("stock_id") ? p["stocks"].at(integer(b, "stock_id") - 1) : p;
        text << "第 " << b["batch"] << (folded ? " 帖，" : " 批，");
        if (manualPasses(stock))
            text << str(stock["calibration"]["manual"], "front_file") << " 正面第 " << a << "–" << z
                 << " 张";
        else
            text << file << " 第 " << a << "–" << z << " 张（PDF 第 " << sides * (a - 1) + 1 << "–"
                 << sides * z << " 面）";
        text << "，正文 P" << b["first"] << "–" << b["last"];
        if (b.contains("creep")) {
            const auto &c = b["creep"];
            text << "，套入 " << c["nested_layers"] << " 层";
            if (c["mode"] == "off")
                text << "，未补偿爬移";
            else {
                text << "，每页向书脊最多内移 " << c["max_shift_mm"] << " mm";
                if (c["limited"])
                    text << "（预计 " << c["estimated_mm"] << " mm，已按内侧留白限制）";
            }
        }
        if (folded)
            text << "，补白 " << b["padding"] << " 面。\n";
        else
            text << "，去掉末尾 " << b["empty_leaves"] << " 张全空填充叶。\n";
    }
    if (p.contains("alignment_blanks"))
        for (auto &b : p["alignment_blanks"])
            text << "保留正文第 " << b["position"] << " 面的对位空白。\n";
    if (p.contains("spreads"))
        for (auto &s : p["spreads"])
            text << "原稿 " << s["source"] << " 拆成正文 " << s["first"] << "、"
                 << integer(s, "first") + 1 << " 两个对开页。\n";
    if (p.contains("inserts") && !p["inserts"].empty()) {
        text
            << "插页按未插入时的正文叶数定位，同一位置按文件号叠放。正面实线为裁边，虚线为折线。\n";
        for (auto &s : p["inserts"]) {
            int n = s["after_body_leaf"];
            if (s.contains("copy"))
                text << "第 " << s["copy"] << " 份  ";
            if (manualPasses(s)) {
                const auto &m = s["calibration"]["manual"];
                text << str(m, "front_file") << " + " << str(m, "back_file") << "  "
                     << str(m, "instruction");
            } else
                text << str(s, "file");
            text << "  放在" << (n ? "正文第 " + to_string(n) + " 张书叶后" : "正文之前")
                 << "，组装后为全书第 " << s["assembled_leaf"] << " 张书叶。\n";
            text << "正面原稿 " << s["front"]["source"] << "，背面原稿 "
                 << (s["back"]["source"].is_null() ? "空白" : s["back"]["source"].dump()) << "。"
                 << str(s, "media") << " ";
            if (!manualPasses(s))
                paper(s);
            else
                text << s["paper_mm"] << " mm，手动双面，"
                     << (s.value("mode", "default") == "color"  ? "彩印"
                         : s.value("mode", "default") == "mono" ? "黑白"
                                                                : "驱动默认");
            thickness(s);
            text << "。\n";
            text << "裁后展开 " << s["trim_mm"] << "，裁边左上右下（mm） " << s["trim_box_mm"]
                 << "。\n";
            if (!s["relief_box_mm"].is_null())
                text << "先沿 L 形线裁去下折翼书脊侧缺口 " << s["relief_box_mm"]
                     << "，避开胶线及打孔。\n";
            for (auto &f : s["folds"])
                text << "距原纸" << (f["axis"] == "x" ? "左" : "上") << "边 " << f["at_mm"]
                     << " mm，将"
                     << (f["from_edge"] == "bottom" ? "下"
                         : f["from_edge"] == "left" ? "左"
                                                    : "右")
                     << "侧 " << f["flap_mm"] << " mm 向内折。\n";
            if (!s["folds"].empty())
                text << "折后 " << s["closed_mm"] << " mm。先试折再装订。\n";
            for (auto &warning : s["warnings"])
                if (warning == "flat_insert_extends_beyond_body")
                    text << "此平插页大于正文，装订后会突出。\n";
        }
    }
    return text.str();
}
struct Bundle {
    unique_ptr<archive, decltype(&archive_write_free)> zip{archive_write_new(), archive_write_free};
    void check(int code) {
        if (code != ARCHIVE_OK)
            ioerror("cannot write ZIP");
    }
    Bundle(const fs::path &path) {
        check(archive_write_set_format_zip(zip.get()));
        check(archive_write_open_filename_w(zip.get(), path.wstring().c_str()));
    }
    void entry(string name, int64_t length) {
        unique_ptr<archive_entry, decltype(&archive_entry_free)> e(archive_entry_new(),
                                                                   archive_entry_free);
        archive_entry_set_pathname(e.get(), name.c_str());
        archive_entry_set_size(e.get(), length);
        archive_entry_set_filetype(e.get(), AE_IFREG);
        archive_entry_set_perm(e.get(), 0644);
        check(archive_write_header(zip.get(), e.get()));
    }
    void put(const char *data, size_t n) {
        if (archive_write_data(zip.get(), data, n) != static_cast<la_ssize_t>(n))
            ioerror("short ZIP write");
    }
    void file(string name, const fs::path &path) {
        entry(name, fs::file_size(path));
        ifstream f(path, ios::binary);
        char data[65536];
        while (f) {
            f.read(data, sizeof data);
            if (f.gcount())
                put(data, f.gcount());
        }
        if (!f.eof())
            ioerror("cannot read generated PDF");
    }
    void text(string name, const string &data) {
        entry(name, data.size());
        put(data.data(), data.size());
    }
};
void gangPDF(const J &p, const J &stock, const Sources &books, const fs::path &path, bool marks,
             int pass, const J *selected = nullptr) {
    Writer writer(nullptr);
    vector<const J *> parents;
    if (selected) {
        for (int number : *selected)
            parents.push_back(&p["items"].at(number - 1));
    } else
        for (const auto &item : p["items"])
            if (item["stock_id"] == stock["id"])
                parents.push_back(&item);
    if (!selected&&pass == 1 && stock["calibration"]["manual"]["reverse"] == true)
        reverse(parents.begin(), parents.end());
    for (const auto *item : parents)
        for (int side = 0; side < integer(stock, "sides"); ++side) {
            if (pass >= 0 && pass != side)
                continue;
            writer.src = nullptr;
            Canvas c(writer, stock["paper_mm"]);
            const char *matrix = side ? "back_matrix" : "front_matrix";
            if (stock.contains("calibration"))
                c.matrix(stock["calibration"][matrix]);
            for (const auto &piece : item->at("pieces")) {
                int book = piece["book"];
                writer.src = books.at(book - 1).get();
                c.data << "q ";
                c.matrix(piece[matrix]);
                for (const auto &cell : piece[side ? "back" : "front"]) {
                    if (writer.src)
                        c.place(cell, piece["book_sheet"], side, str(stock, "axis"));
                    else if (integer(cell, "source")) {
                        J label = cell;
                        label["copy"] = piece["copy"];
                        label["book"] = book;
                        c.number(label, piece["book_sheet"], side,
                                 integer(stock, "sides") == 1 ? "simplex" : str(stock, "axis"));
                    }
                }
                if (marks && !side)
                    for (const auto &guide : piece["guides_mm"]) {
                        const auto &a = guide["segment"];
                        double x = a[0], y = a[1], u = a[2], v = a[3];
                        if (guide["kind"] == "fold") {
                            double dx = x == u ? 0 : 5, dy = y == v ? 0 : 5;
                            c.line(x, y, x + dx, y + dy, "[1 2]", .45);
                            c.line(u - dx, v - dy, u, v, "[1 2]", .45);
                        } else
                            c.line(x, y, u, v, guide["kind"] == "slit" ? "[]" : "[3 3]", .45);
                    }
                c.data << "Q\n";
            }
            if (marks && !side)
                for (const auto &line : item->at("cuts_mm"))
                    c.line(line[0], line[1], line[2], line[3], "[3 3]", .4);
            c.identify(p,item->at("sheet"),side==1);
            c.finish();
        }
    writer.write(path);
}

void writeGang(const J &p, const Sources &books, const fs::path &path, bool bundle, bool marks) {
    if (!bundle) {
        gangPDF(p, p["stocks"][0], books, path, marks, -1);
        return;
    }
    Bundle zip(path);
    const auto tmp = path.parent_path() / "part.pdf";
    ostringstream list;
    list << "\xEF\xBB\xBF" << "MangaPr 多书合版 · 实际大小 100%，保留所有空白面。\n"
         << "按正面左上角量取坐标，单位 mm。每刀只切指定线段所在的纸块。"
            "裁下后将各块旋回正向，按书号、份号、帖号和书内纸号分拣。\n";
    if (p.contains("supplies"))
        for (const auto &s : p["supplies"]) {
            list << "库存 #" << s["id"] << " " << str(s, "label") << " " << s["paper_mm"]
                 << " mm，使用 " << s["consumed"] << " 张";
            if (!s["remaining"].is_null())
                list << "，剩余 " << s["remaining"] << " 张";
            list << "\n";
        }
    for (const auto &book : p["books"]) {
        list << "\n书 " << book["id"] << "  " << str(book, "label") << "  " << book["copies"]
             << " 份，成品 " << book["leaf_mm"] << " mm，"
             << (book["binding"] == "left" ? "左" : "右") << "装订。";
        if (book["imposition"] == "cut-stack")
            list << "书叶按书内纸号由小到大叠齐。";
        for (const auto &step : book.value("fold_steps", arr()))
            if (step["action"] != "flat")
                list << str(step, "instruction");
        list << "\n";
    }
    auto emit = [&](const J &s, bool insert) {
        const bool manual = manualPasses(s);
        if(s.contains("supply_id"))list << "\n库存 #" << s["supply_id"] << " 共 " << s["sheets"] << " 张";
        list << "\n"
             << s["paper_mm"] << " mm  "
             << str(schema()["paper_profiles"].at(str(s, "paper_profile")), "name") << " "
             << str(s, "media") << " " << s["thickness_mm"] << " mm "
             << (s["gsm"].is_null() ? string() : s["gsm"].dump() + " g/m² ")
             << (str(s, "mode") == "color"  ? "彩印"
                 : str(s, "mode") == "mono" ? "黑白"
                                            : "默认")
             << "  ";
        for (int pass = manual ? 0 : -1; pass <= (manual ? 1 : -1); ++pass) {
            string file = manual
                              ? str(s["calibration"]["manual"], pass ? "back_file" : "front_file")
                              : str(s, "file");
            if (insert)
                writeInsert(s, tmp, books.at(integer(s, "book") - 1).get(), pass);
            else
                gangPDF(p, s, books, tmp, marks, pass);
            zip.file(file, tmp);
            list << file << "  ";
        }
        if (manual)
            list << str(s["calibration"]["manual"], "instruction");
        else if (integer(s, "sides") == 1)
            list << (insert ? "单面，仅印第 1 面" : "单面");
        else
            list << (s["flip"] == "long" ? "长边翻转" : "短边翻转");
        list << "\n";
    };
    for (const auto &stock : p["stocks"]) {
        emit(stock, false);
        for (const auto &item : p["items"]) {
            if (stock["id"] != item["stock_id"])
                continue;
            list << "全卷 #" << item["sheet"] << "，文件内第 " << item["file_sheet"] << " 张";
            if (manualPasses(stock)) {
                const int front = item["file_sheet"];
                const int back = stock["calibration"]["manual"]["reverse"] == true
                                     ? integer(stock, "sheets") + 1 - front
                                     : front;
                list << "（正面文件第 " << front << " 页，背面文件第 " << back << " 页）";
            }
            list << "\n";
            int step = 0;
            for (auto &line : item["cuts_mm"])
                list << "  刀 " << ++step << "  [x1,y1,x2,y2] " << line << "\n";
            for (const auto &piece : item["pieces"]) {
                list << "  左上至右下 " << piece["box_mm"] << "  书 " << piece["book"] << " 第 "
                     << piece["copy"] << " 份，第 " << piece["batch"] << " 帖/批，书内 #"
                     << piece["book_sheet"] << (piece["rotation"] == 90 ? "，逆时针转 90°" : "");
                for (auto face : {"front", "back"}) {
                    if (piece[face].empty())
                        continue;
                    J ids = arr();
                    for (const auto &cell : piece[face])
                        ids.push_back(cell["source"]);
                    list << (string(face) == "front" ? "，正面原稿 " : "，背面原稿 ") << ids;
                }
                list << "\n";
            }
        }
    }
    for (const auto &s : p["inserts"]) {
        emit(s, true);
        list << "书 " << s["book"] << " 第 " << s["copy"] << " 份，装入第 " << s["assembled_leaf"]
             << " 叶，按实线裁边，虚线折叠。\n";
    }
    zip.text("assembly.txt", list.str());
    zip.text("assembly.json", p.dump());
    zip.check(archive_write_close(zip.zip.get()));
}

struct Staging {
    fs::path folder;
    explicit Staging(fs::path parent) {
        random_device random;
        for (int i = 0; i < 8; i++) {
            auto path = parent / (".mangapr-" + to_string(random()) + "-" + to_string(random()));
            if (fs::create_directory(path)) {
                folder = path;
                return;
            }
        }
        ioerror("cannot create staging directory");
    }
    ~Staging() {
        error_code ec;
        for (auto file : {"part.pdf", "result.pdf", "result.zip"})
            fs::remove(folder / file, ec);
        fs::remove(folder, ec);
    }
};
} // namespace
void save(const J &j, J &p, Source *src, const Sources *books) {
    auto dest = fs::absolute(pathOf(str(j, "output"))).lexically_normal();
    string ext = lower(utf8(dest.extension()));
    bool bundle = ext == ".zip" && (books || j["command"] == "export" || p.value("manual_bundle", false));
    if (p.contains("subset")) {
        require(!p["subset"]["files"].empty(), "no printable sides selected");
        require(bundle || !p["subset"]["requires_bundle"].get<bool>(),
                "selection spans multiple print files; use .zip");
    } else
        require(bundle || !p.value("requires_bundle", false),
                "mixed stocks and inserts require an output ending in .zip; manual duplex also "
                "requires .zip");
    require(bundle || ext == ".pdf", "output must end in .pdf or use .zip for an export bundle");
    bool overwrite = j["overwrite"], marks = j["command"] == "proof" || j.value("cut_marks", false);
    auto exists = []() { throw Failure("output already exists", "output_exists", 3); };
    if (fs::exists(dest)) {
        if (books)
            for (auto &book : *books)
                require(!book || !fs::equivalent(dest, book->path),
                        "cannot overwrite an input book");
        require(!src || !fs::equivalent(dest, src->path), "cannot overwrite the source");
        if (!overwrite)
            exists();
    }
    Staging stage(dest.parent_path());
    auto path = stage.folder / (bundle ? "result.zip" : "result.pdf");
    if (books && !p.contains("subset")) {
        writeGang(p, *books, path, bundle, marks);
    } else if (j["command"] == "calibrate") {
        testPDF(p, str(j, "test"), path);
    } else if (p.contains("subset")) {
        unique_ptr<Bundle> zip;
        if (bundle)
            zip = make_unique<Bundle>(path);
        const auto tmp = bundle ? stage.folder / "part.pdf" : path;
        ostringstream list;
        list << "\xEF\xBB\xBF"
             << "MangaPr 局部打印单 · 原全卷纸号，正文之后为独立插页或折页。\n"
             << "按实际大小 100% 打印，保留空白面。单面文件关闭驱动双面和逆序。"
                "补背面时仅放入对应纸张，核对进纸方向和顺序。\n";
        if (p["subset"].contains("marked_faces"))
            list << "废边识别标记 " << p["subset"]["marked_faces"] << "/"
                 << p["subset"]["pdf_pages"] << " 面，空间不足的面不印标记。\n";
        if (books)
            for (auto &book : p["books"])
                list << "书 " << book["id"] << " " << str(book, "label") << "，成品 "
                     << book["leaf_mm"] << " mm\n";
        if (p.contains("copies"))
            list << "正文原纸含 " << p["copies"] << " 份，按整张补印，裁开后各自配齐。\n";
        vector<const J *> lookup(integer(p, "sheets") + 1);
        if (!books)
            for (const auto &batch : p.at("batches"))
                for (const auto &sheet : batch["items"])
                    lookup.at(integer(sheet, "sheet")) = &sheet;
        for (const auto &file : p["subset"]["files"]) {
            int id = file["stock_id"], insert = file["insert"];
            const J &stock = insert ? p["inserts"].at(insert - 1) : id ? p["stocks"].at(id - 1) : p;
            int pass = file["side"] == "both" ? -1 : file["side"] == "back" ? 1 : 0;
            if (insert)
                writeInsert(stock, tmp, books ? books->at(integer(stock, "book") - 1).get() : src,
                            pass, &p, integer(p, "sheets") + insert);
            else if (books)
                gangPDF(p, stock, *books, tmp, marks, pass, &file["sheets"]);
            else
                writeBody(p, stock, id, tmp, src, marks, pass, &file["sheets"], &lookup);
            if (zip)
                zip->file(str(file, "file"), tmp);
            list << "\n"
                 << str(file, "file") << "  " << file["paper_mm"] << " mm  "
                 << str(schema()["paper_profiles"].at(str(stock, "paper_profile")), "name") << "  "
                 << (file["mode"] == "mono"    ? "黑白"
                     : file["mode"] == "color" ? "彩色"
                                               : "默认")
                 << "  "
                 << (pass == 1                ? "仅背面"
                     : pass == 0              ? "仅正面"
                     : file["flip"] == "long" ? "长边双面"
                                              : "短边双面")
                 << "  文件内纸号顺序 " << file["sheets"] << "\n";
            if (file.contains("chunk"))
                list << "分包 " << file["chunk"] << "/" << file["chunks"] << "，同号正背面配套。\n";
            if (file.contains("supply_id"))
                list << "原库存 #" << file["supply_id"] << " " << str(file, "media") << "\n";
            if (stock.contains("thickness_mm"))
                list << "纸厚 " << stock["thickness_mm"] << " mm "
                     << (stock.contains("gsm") && stock["gsm"].is_number()
                             ? stock["gsm"].dump() + " g/m²"
                             : "")
                     << "\n";
            if (books && !insert)
                for (int sheet : file["sheets"]) {
                    const auto &original = p["items"].at(sheet - 1);
                    list << "原纸 #" << sheet << " · 原文件第 " << original["file_sheet"]
                         << " 张。正面刀序 [x1,y1,x2,y2] mm " << original["cuts_mm"] << "\n";
                    for (const auto &piece : original["pieces"])
                        list << "  " << piece["box_mm"] << " 书 " << piece["book"] << " 第 "
                             << piece["copy"] << " 份，第 " << piece["batch"] << " 帖/批，书内 #"
                             << piece["book_sheet"]
                             << (piece["rotation"] == 90 ? "，裁后逆时针转 90°" : "") << "\n";
                }
            if (books && insert)
                list << "书 " << stock["book"] << " ";
            if (manualPasses(stock))
                list << str(file, "instruction") << "\n";
            if (insert && stock.contains("copy"))
                list << "第 " << stock["copy"] << " 份 ";
            if (insert)
                list << "装入全书第 " << stock["assembled_leaf"] << " 张书叶处。\n";
        }
        if (zip) {
            zip->text("assembly.txt", list.str());
            zip->text("assembly.json", p.dump());
            zip->check(archive_write_close(zip->zip.get()));
        }
    } else if (bundle) {
        Bundle zip(path);
        auto tmp = stage.folder / "part.pdf";
        auto write = [&](const J &stock, bool insert, int id) {
            auto pass = [&](int side) {
                if (insert)
                    writeInsert(stock, tmp, src, side);
                else
                    writeBody(p, stock, id, tmp, src, marks, side);
            };
            if (manualPasses(stock)) {
                const auto &info = stock["calibration"];
                pass(0);
                zip.file(info["manual"]["front_file"], tmp);
                pass(1);
                zip.file(info["manual"]["back_file"], tmp);
                testPDF(info, "guide", tmp);
                zip.file(info["manual"]["guide_file"], tmp);
            } else {
                pass(-1);
                zip.file(str(stock, "file", "body.pdf"), tmp);
            }
        };
        if (p.contains("stocks")) {
            for (const auto &stock : p["stocks"])
                if (integer(stock, "sheets"))
                    write(stock, false, integer(stock, "id"));
        } else if (integer(p, "sheets"))
            write(p, false, 0);
        if (p.contains("inserts"))
            for (const auto &insert : p["inserts"])
                write(insert, true, 0);
        zip.text("assembly.txt", assembly(p));
        zip.text("assembly.json", p.dump());
        zip.check(archive_write_close(zip.zip.get()));
    } else
        writeBody(p, p, 0, path, src, marks);
    if (overwrite)
        fs::rename(path, dest);
    else {
        error_code ec;
        fs::create_hard_link(path, dest, ec);
        if (ec == errc::file_exists)
            exists();
        if (ec)
            ioerror(ec.message());
    }
    p["output"] = utf8(dest);
}
} // namespace mp
