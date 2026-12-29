// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "core.hpp"
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#include <archive.h>
#include <archive_entry.h>
#include <memory>

namespace mp {
// The CLI processes requests sequentially. Convert MuPDF longjmp errors at
// each C call boundary, never across a C++ object requiring destruction.
inline thread_local fz_context *ctx = nullptr;
template <typename F> auto checked(F f) {
    using T = decltype(f());
    static_assert(is_trivial_v<T>);
    T value{};
    fz_var(value);
    fz_try(ctx) {
        value = f();
    }
    fz_catch(ctx) {
        throw Failure(fz_convert_error(ctx, nullptr));
    }
    return value;
}
#define MU(expr) ::mp::checked([&]() { return (expr); })
#define ACTION(expr)                                                                               \
    ::mp::checked([&]() {                                                                          \
        expr;                                                                                      \
        return 0;                                                                                  \
    })
template <auto Drop> struct Release {
    template <typename T> void operator()(T *p) const noexcept { Drop(ctx, p); }
};
template <class T, auto Drop> using Handle = unique_ptr<T, Release<Drop>>;
using Buffer = Handle<fz_buffer, fz_drop_buffer>;
using Image = Handle<fz_image, fz_drop_image>;
using Pixels = Handle<fz_pixmap, fz_drop_pixmap>;
using Document = Handle<pdf_document, pdf_drop_document>;
using PdfPage = Handle<pdf_page, pdf_drop_page>;
using Obj = Handle<pdf_obj, pdf_drop_obj>;
using Graft = Handle<pdf_graft_map, pdf_drop_graft_map>;
using Stream = Handle<fz_stream, fz_drop_stream>;
inline Buffer buffer(const string &data) {
    return Buffer(MU(fz_new_buffer_from_copied_data(
        ctx, reinterpret_cast<const unsigned char *>(data.data()), data.size())));
}
inline string bytes(fz_buffer *data) {
    unsigned char *p = nullptr;
    size_t size = MU(fz_buffer_storage(ctx, data, &p));
    return size ? string(reinterpret_cast<char *>(p), size) : "";
}
struct Sample {
    PdfPage page;
    Image img;
    Size size{};
    int orient = 1;
    Pixels render(int edge) const;
};
struct Entry {
    string name;
    int index = -1;
    int64_t length = 0;
};
struct Source {
    fs::path path;
    Document pdf;
    vector<Entry> files;
    unique_ptr<archive, decltype(&archive_read_free)> zip{nullptr, archive_read_free};
    int cursor = 0;
    explicit Source(string input);
    Sample load(int id);
    J inspect(const J &j);
    void openZip();
    string read(const Entry &e);
};
using Sources = vector<unique_ptr<Source>>;
J gangRequest(const J &j);
void save(const J &request, J &plan, Source *src, const Sources *books = nullptr);
} // namespace mp
