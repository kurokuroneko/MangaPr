// SPDX-License-Identifier: AGPL-3.0-only
#include "media.hpp"
#include <random>
namespace mp {
namespace {
double val(const J &a, int i) {
    return a.at(i).get<double>();
}
struct Rect {
    double x, y, r, b;
    Rect(const J &a) : x(val(a, 0)), y(val(a, 1)), r(val(a, 2)), b(val(a, 3)) {}
    double width() const { return r - x; }
    double height() const { return b - y; }
};
struct Writer {
    Source *src;
    Document doc;
    Graft map;
    Writer(Source *s) : src(s), doc(MU(pdf_create_document(ctx))) {
        if (src && src->pdf)
            map.reset(MU(pdf_new_graft_map(ctx, doc.get())));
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
    pdf_obj *objects;
    ostringstream data;
    Canvas(Writer &writer, const J &size)
        : out(writer), w(val(size, 0)), h(val(size, 1)),
          resources(MU(pdf_new_dict(ctx, out.doc.get(), 2))) {
        data << fixed << setprecision(7);
        objects = MU(pdf_dict_put_dict(ctx, resources.get(), PDF_NAME(XObject), 4));
        if (!out.src) {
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
        text(axis == "left-right" ? "FLIP L/R" : "FLIP T/B", .036, .235);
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
            Obj res(original ? MU(pdf_graft_mapped_object(ctx, out.map.get(), original))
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
        string key = "S" + to_string(id) + "_" + str(cell, "half");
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
void writeBody(const J &plan, const J &stock, int id, const fs::path &path, Source *source,
               bool marks) {
    Writer writer(source);
    for (auto &batch : plan.at("batches")) {
        if (integer(batch, "stock_id") != id)
            continue;
        for (auto &sheet : batch["items"])
            for (bool back : {false, true}) {
                Canvas canvas(writer, stock["paper_mm"]);
                for (auto &cell : sheet[back ? "back" : "front"])
                    canvas.place(cell, sheet["sheet"], back, str(stock, "axis"));
                if (marks && !back)
                    canvas.marks(stock["cuts_mm"]);
                canvas.finish();
            }
    }
    writer.write(path);
}
void writeInsert(const J &insert, const fs::path &path, Source *source) {
    Writer writer(source);
    for (bool back : {false, true}) {
        Canvas canvas(writer, insert["paper_mm"]);
        canvas.place(insert[back ? "back" : "front"], 1, back, str(insert, "axis"));
        if (!back)
            canvas.trim(insert);
        canvas.finish(&insert);
    }
    writer.write(path);
}

string assembly(const J &p) {
    ostringstream text;
    text << "\xEF\xBB\xBF"
         << "MangaPr 装配单\n按实际大小 100% "
            "打印，每面一页，不跳过空白背面。以原纸正面左上角为坐标原点，单位 mm。\n"
         << "各批分别裁切，正面朝上，纸号小的在上。正面从左到右、从上到下依次取叠，按批号从上到下合"
            "叠。\n"
         << "装订侧为" << (p["binding"] == "right" ? "右" : "左") << "侧。正文统一裁成 "
         << val(p["leaf_mm"], 0) << " × " << val(p["leaf_mm"], 1) << " mm。\n"
         << "请在驱动中选择颜色模式，PDF 保留原稿颜色。指定页的另一面使用相同纸张和模式。\n";
    auto paper = [&](const J &s) {
        text << val(s["paper_mm"], 0) << " × " << val(s["paper_mm"], 1) << " mm，"
             << (s["flip"] == "long" ? "长边" : "短边") << "翻转";
        if (s.contains("mode"))
            text << "，"
                 << (s["mode"] == "color"  ? "彩印"
                     : s["mode"] == "mono" ? "黑白"
                                           : "驱动默认");
    };
    auto body = [&](const J &s) {
        if (!integer(s, "sheets"))
            return;
        text << str(s, "file", "body.pdf") << "  " << str(s, "label") << "  ";
        paper(s);
        text << "，共 " << s["sheets"] << " 张。\n";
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
        auto &first = b["items"].front();
        auto &last = b["items"].back();
        int a = integer(first, "file_sheet", first["sheet"]),
            z = integer(last, "file_sheet", last["sheet"]);
        string file = b.contains("stock_id")
                          ? str(p["stocks"].at(integer(b, "stock_id") - 1), "file")
                          : "body.pdf";
        text << "第 " << b["batch"] << " 批，" << file << " 第 " << a << "–" << z << " 张（PDF 第 "
             << 2 * a - 1 << "–" << 2 * z << " 面），正文 P" << b["first"] << "–" << b["last"]
             << "，去掉末尾 " << b["empty_leaves"] << " 张全空填充叶。\n";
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
            text << str(s, "file") << "  放在"
                 << (n ? "正文第 " + to_string(n) + " 张书叶后" : "正文之前") << "，组装后为全书第 "
                 << s["assembled_leaf"] << " 张书叶。\n";
            text << "正面原稿 " << s["front"]["source"] << "，背面原稿 "
                 << (s["back"]["source"].is_null() ? "空白" : s["back"]["source"].dump()) << "。"
                 << str(s, "media") << " ";
            paper(s);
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
void save(const J &j, J &p, Source *src) {
    auto dest = fs::absolute(pathOf(str(j, "output"))).lexically_normal();
    string ext = lower(utf8(dest.extension()));
    bool bundle = ext == ".zip" && j["command"] == "export";
    require(bundle || !p.value("requires_bundle", false),
            "mixed stocks and inserts require an output ending in .zip");
    require(bundle || ext == ".pdf", "output must end in .pdf or use .zip for an export bundle");
    bool overwrite = j["overwrite"], marks = j["command"] == "proof" || j.value("cut_marks", false);
    auto exists = []() { throw Failure("output already exists", "output_exists", 3); };
    if (fs::exists(dest)) {
        require(!src || !fs::equivalent(dest, src->path), "cannot overwrite the source");
        if (!overwrite)
            exists();
    }
    Staging stage(dest.parent_path());
    auto path = stage.folder / (bundle ? "result.zip" : "result.pdf");
    if (bundle) {
        Bundle zip(path);
        auto tmp = stage.folder / "part.pdf";
        if (p.contains("stocks")) {
            for (auto &stock : p["stocks"])
                if (integer(stock, "sheets")) {
                    writeBody(p, stock, stock["id"], tmp, src, marks);
                    zip.file(stock["file"], tmp);
                }
        } else if (integer(p, "sheets")) {
            writeBody(p, p, 0, tmp, src, marks);
            zip.file("body.pdf", tmp);
        }
        if (p.contains("inserts"))
            for (auto &insert : p["inserts"]) {
                writeInsert(insert, tmp, src);
                zip.file(insert["file"], tmp);
            }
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
