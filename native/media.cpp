// SPDX-License-Identifier: AGPL-3.0-only
#include "media.hpp"
#include <webp/decode.h>
#include <libexif/exif-data.h>

namespace mp {
constexpr int64_t maxBytes = 128LL << 20;
static bool isPicture(string name) {
    auto p = name.find_last_of('.');
    if (p == string::npos)
        return false;
    auto ext = lower(name.substr(p));
    return ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".webp";
}
void Source::openZip() {
    zip.reset(archive_read_new());
    require(bool(zip), "cannot allocate ZIP reader");
    archive_read_support_format_zip_seekable(zip.get());
    auto res = archive_read_open_filename_w(zip.get(), path.wstring().c_str(), 65536);
    require(res == ARCHIVE_OK, "invalid or unreadable ZIP/CBZ");
    cursor = 0;
}
Source::Source(string input) : path(pathOf(input)) {
    if (!fs::exists(path))
        ioerror("cannot open " + input);
    string ext = lower(utf8(path.extension()));
    if (fs::is_directory(path)) {
        for (auto &item : fs::recursive_directory_iterator(path)) {
            auto name = utf8(item.path().lexically_relative(path));
            replace(name.begin(), name.end(), '\\', '/');
            if (item.is_regular_file() && isPicture(name))
                files.push_back({name});
            require(files.size() <= 10000, "expected 1..10000 source pages");
        }
    } else if (ext == ".pdf") {
        pdf.reset(MU(pdf_open_document(ctx, input.c_str())));
        require(!MU(pdf_needs_password(ctx, pdf.get())), "expected a readable, unencrypted PDF");
        int n = MU(pdf_count_pages(ctx, pdf.get()));
        require(n > 0 && n <= 10000, "expected 1..10000 source pages");
        for (int i = 1; i <= n; i++)
            files.push_back({to_string(i)});
        return;
    } else if (ext == ".zip" || ext == ".cbz") {
        openZip();
        archive_entry *e = nullptr;
        int64_t sum = 0;
        for (;;) {
            int status = archive_read_next_header(zip.get(), &e);
            if (status == ARCHIVE_EOF)
                break;
            require(status == ARCHIVE_OK, "cannot read ZIP directory");
            int index = cursor++;
            const char *raw = archive_entry_pathname_utf8(e);
            require(raw != nullptr, "cannot decode ZIP filename");
            string name = raw;
            if (!isPicture(name) || name.starts_with("__MACOSX/") ||
                archive_entry_filetype(e) == AE_IFDIR)
                continue;
            int64_t size = archive_entry_size(e);
            require(!archive_entry_is_encrypted(e) && size >= 0 && size <= maxBytes,
                    "encrypted entry or image larger than 128 MiB");
            sum += size;
            require(sum <= 8LL << 30, "archive exceeds 8 GiB uncompressed");
            files.push_back({name, index, size});
            require(files.size() <= 10000, "expected 1..10000 source pages");
        }
    } else if (isPicture(input))
        files.push_back({utf8(path.filename())});
    else
        throw Failure("input must be a PDF, image, image directory, CBZ or ZIP");
    require(files.size() > 0 && files.size() <= 10000, "expected 1..10000 source pages");
    stable_sort(files.begin(), files.end(),
                [](const Entry &a, const Entry &b) { return natural(a.name, b.name); });
}
string Source::read(const Entry &e) {
    if (e.index < 0) {
        auto file = fs::is_directory(path) ? path / pathOf(e.name) : path;
        auto size = fs::file_size(file);
        require(size <= maxBytes, "oversized image " + e.name);
        string data(size, '\0');
        ifstream f(file, ios::binary);
        if (!f.read(data.data(), size))
            ioerror("cannot read " + e.name);
        return data;
    }
    if (cursor > e.index)
        openZip();
    archive_entry *header = nullptr;
    while (cursor <= e.index) {
        require(archive_read_next_header(zip.get(), &header) == ARCHIVE_OK,
                "cannot find ZIP entry");
        ++cursor;
    }
    string data(e.length, '\0');
    int64_t n = 0;
    while (n < e.length) {
        auto k = archive_read_data(zip.get(), data.data() + n, e.length - n);
        require(k > 0, "truncated ZIP entry");
        n += k;
    }
    char extra;
    require(archive_read_data(zip.get(), &extra, 1) == 0, "incorrect ZIP entry size or CRC");
    return data;
}
static void imageLimit(int w, int h) {
    require(w > 0 && h > 0 && int64_t(w) * h <= 80000000,
            "invalid image size or image exceeds 80 MP");
}
// MuPDF handles JPEG orientation internally. PNG and WebP can carry an
// equivalent TIFF record inside their eXIf / EXIF chunk.
static int chunkOrientation(string_view data) {
    bool png = data.starts_with("\x89PNG\r\n\x1a\n");
    if (!png && !(data.starts_with("RIFF") && data.size() >= 12 && data.substr(8, 4) == "WEBP"))
        return 0;
    size_t offset = png ? 8 : 12;
    while (offset + 8 <= data.size()) {
        string_view tag = data.substr(offset + (png ? 4 : 0), 4);
        size_t n = 0;
        for (int i = 0; i < 4; ++i)
            n = (n << 8) | static_cast<unsigned char>(data[offset + (png ? i : 7 - i)]);
        offset += 8;
        if (n > data.size() - offset)
            break;
        if (tag == (png ? "eXIf" : "EXIF")) {
            auto exif = data.substr(offset, n);
            string record;
            if (!exif.starts_with(string_view("Exif\0\0", 6)))
                record.assign("Exif\0\0", 6);
            record.append(exif);
            unique_ptr<ExifData, decltype(&exif_data_unref)> info(
                exif_data_new_from_data(reinterpret_cast<const unsigned char *>(record.data()),
                                        record.size()),
                exif_data_unref);
            if (!info)
                break;
            auto entry = exif_content_get_entry(info->ifd[EXIF_IFD_0], EXIF_TAG_ORIENTATION);
            if (!entry || entry->size < 2 || !entry->data)
                break;
            unsigned orientation =
                exif_get_short(entry->data, exif_data_get_byte_order(info.get()));
            constexpr int mupdf[] = {0, 1, 5, 3, 7, 6, 4, 8, 2};
            if (orientation <= 8)
                return mupdf[orientation];
            break;
        }
        offset += n + (png ? 4 : n % 2);
    }
    return 0;
}
Sample Source::load(int id) {
    require(id >= 1 && id <= int(files.size()), "thumbnail page outside source");
    Sample s;
    if (pdf) {
        s.page.reset(MU(pdf_load_page(ctx, pdf.get(), id - 1)));
        auto bounds = MU(pdf_bound_page(ctx, s.page.get(), FZ_CROP_BOX));
        s.size = {bounds.x1 - bounds.x0, bounds.y1 - bounds.y0};
        require(s.size.w > 0 && s.size.h > 0, "invalid PDF page size");
        return s;
    }
    auto data = read(files[id - 1]);
    auto raw = reinterpret_cast<const uint8_t *>(data.data());
    int w, h;
    if (WebPGetInfo(raw, data.size(), &w, &h)) {
        imageLimit(w, h);
        unique_ptr<uint8_t, decltype(&WebPFree)> rgba(WebPDecodeRGBA(raw, data.size(), &w, &h),
                                                      WebPFree);
        require(bool(rgba), "invalid WebP");
        Pixels pix(MU(fz_new_pixmap(ctx, fz_device_rgb(ctx), w, h, nullptr, 0)));
        for (int i = 0; i < h; i++) {
            auto d = pix->samples + i * pix->stride;
            auto src = rgba.get() + 4 * i * w;
            for (int x = 0; x < w; ++x, src += 4)
                for (int k = 0; k < 3; k++)
                    *d++ = 255 - ((255 - src[k]) * src[3] + 127) / 255;
        }
        s.img.reset(MU(fz_new_image_from_pixmap(ctx, pix.get(), nullptr)));
    } else {
        auto buf = buffer(data);
        s.img.reset(MU(fz_new_image_from_buffer(ctx, buf.get())));
    }
    w = s.img->w;
    h = s.img->h;
    imageLimit(w, h);
    if (int orientation = chunkOrientation(data))
        s.img->orientation = orientation;
    s.orient = MU(fz_image_orientation(ctx, s.img.get()));
    if (s.orient > 0 && s.orient % 2 == 0)
        swap(w, h);
    s.size = {double(w), double(h)};
    return s;
}
Pixels Sample::render(int edge) const {
    double scale = edge / max(size.w, size.h);
    if (page) {
        auto transform = fz_scale(scale, scale);
        return Pixels(MU(fz_new_pixmap_from_page_contents(ctx, (fz_page *)page.get(), transform,
                                                          fz_device_rgb(ctx), 0)));
    }
    scale = min(1., scale);
    int w = max(1, int(round(size.w * scale))), h = max(1, int(round(size.h * scale)));
    Pixels pix(MU(fz_new_pixmap(ctx, fz_device_rgb(ctx), w, h, nullptr, 0)));
    ACTION(fz_clear_pixmap_with_value(ctx, pix.get(), 255));
    Handle<fz_device, fz_drop_device> device(MU(fz_new_draw_device(ctx, fz_identity, pix.get())));
    auto matrix = fz_concat(MU(fz_image_orientation_matrix(ctx, img.get())), fz_scale(w, h));
    ACTION(fz_fill_image(ctx, device.get(), img.get(), matrix, 1, fz_default_color_params));
    ACTION(fz_close_device(ctx, device.get()));
    return pix;
}
static J geometry(const vector<Size> &sizes, bool pdf) {
    vector<double> widths, heights, aspects;
    J all = arr(), candidates = arr();
    for (auto s : sizes) {
        widths.push_back(s.w);
        heights.push_back(s.h);
        aspects.push_back(s.w / s.h);
        all.push_back(s.json());
    }
    auto median = [](auto &v) {
        auto m = v.begin() + (v.size() - 1) / 2;
        nth_element(v.begin(), m, v.end());
        return *m;
    };
    double mw = median(widths), mh = median(heights), aspect = median(aspects);
    for (size_t i = 0; i < sizes.size(); i++) {
        auto [w, h] = sizes[i];
        double ratio = w / h / aspect;
        J flags = arr();
        bool wide = w > mw * 1.15, tall = h > mh * 1.15;
        if (wide)
            flags.push_back("wider");
        if (tall)
            flags.push_back("taller");
        if (ratio >= 1.6)
            flags.push_back("wide_aspect");
        if (ratio <= .625)
            flags.push_back("tall_aspect");
        if (flags.empty())
            continue;
        string suggestion = ratio >= 1.6 && ratio <= 2.4 ? "spread"
                            : ratio < 1 / 1.15           ? "tall"
                            : ratio > 1.15               ? "wide"
                            : pdf && wide && tall        ? "both"
                                                         : "review";
        candidates.push_back({{"source", i + 1},
                              {"size", sizes[i].json()},
                              {"flags", flags},
                              {"suggestion", suggestion}});
    }
    return {{"unit", pdf ? "mm" : "px"},
            {"median", {mw, mh}},
            {"sizes", all},
            {"candidates", candidates}};
}
J Source::inspect(const J &job) {
    bool colors = job["color"], geo = job["geometry"];
    J result = {{"pages", files.size()}};
    if (job["names"])
        for (auto &e : files)
            result["names"].push_back(e.name);
    if (!geo && !colors)
        return result;
    vector<Size> sizes;
    J candidates = arr(), pages = arr();
    for (int id = 1; id <= int(files.size()); id++) {
        auto sample = load(id);
        auto [w, h] = sample.size;
        if (pdf) {
            w = round(w / PT * 100) / 100;
            h = round(h / PT * 100) / 100;
        }
        require(min(w, h) > 0, "invalid page size");
        sizes.push_back({w, h});
        if (colors) {
            auto pix = sample.render(384);
            int total = pix->w * pix->h, count = 0;
            require(total > 0 && pix->n == 3, "invalid RGB sample");
            for (int y = 0; y < pix->h; y++) {
                auto p = pix->samples + y * pix->stride;
                for (int x = 0; x < pix->w; x++, p += 3)
                    if (max({p[0], p[1], p[2]}) - min({p[0], p[1], p[2]}) >= 32)
                        ++count;
            }
            double ratio = double(count) / total;
            if (ratio >= .005)
                candidates.push_back(id);
            pages.push_back({{"source", id},
                             {"pixels", total},
                             {"color_pixels", count},
                             {"ratio", round(ratio * 1e8) / 1e8}});
        }
    }
    if (geo)
        result["geometry"] = geometry(sizes, bool(pdf));
    if (colors)
        result["color"] = {{"max_edge", 384},
                           {"min_chroma", 32},
                           {"min_ratio", .005},
                           {"pages", pages},
                           {"candidates", candidates}};
    return result;
}
static string base64(const string &bytes) {
    const string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    string out;
    unsigned val = 0;
    int bits = 0;
    for (unsigned char ch : bytes) {
        val = (val << 8) | ch;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            out += alphabet[(val >> bits) & 63];
        }
    }
    if (bits)
        out += alphabet[(val << (6 - bits)) & 63];
    while (out.size() % 4)
        out += '=';
    return out;
}
J documentRequest(const J &j) {
    unique_ptr<fz_context, decltype(&fz_drop_context)> owner(
        fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT), fz_drop_context);
    ctx = owner.get();
    if (!ctx)
        throw runtime_error("cannot create MuPDF context");
    if (j["command"] == "gang")
        return gangRequest(j);
    unique_ptr<Source> src;
    if (!str(j, "input").empty())
        src = make_unique<Source>(str(j, "input"));
    if (j["command"] == "inspect")
        return src->inspect(j);
    if (j["command"] == "thumbnail") {
        auto sample = src->load(j["page"]);
        auto pix = sample.render(j["max_edge"]);
        Buffer png(MU(fz_new_buffer_from_pixmap_as_png(ctx, pix.get(), fz_default_color_params)));
        return {{"page", j["page"]}, {"mime", "image/png"}, {"base64", base64(bytes(png.get()))}};
    }
    if (j["command"] == "calibrate") {
        J result = calibrate(j.at("calibration"));
        save(j, result, nullptr);
        return result;
    }
    auto result = plan(j, src ? int(src->files.size()) : integer(j, "pages"));
    if (j["command"] != "plan") {
        save(j, result, src.get());
        result.erase("batches");
    }
    return result;
}
} // namespace mp
