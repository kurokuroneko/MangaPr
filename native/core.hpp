// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <nlohmann/json.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>
#include <set>
#include <map>
#include <vector>
#include <string>
#include <algorithm>
#include <sstream>
#include <iomanip>

namespace mp {
using namespace std;
namespace fs = std::filesystem;
using J = nlohmann::json;
using IDs = vector<int>;
constexpr double PT = 72. / 25.4;
struct Failure : runtime_error {
    string code;
    int status;
    Failure(string message, string c = "invalid_request", int s = 2)
        : runtime_error(message), code(c), status(s) {}
};
inline void require(bool ok, const string &msg) {
    if (!ok)
        throw Failure(msg);
}
[[noreturn]] inline void ioerror(string msg) { throw Failure(msg, "file_error", 3); }
inline fs::path pathOf(const string &s) {
    require(s.find('\0') == string::npos, "invalid path");
    return fs::path(std::u8string(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}
inline string utf8(const fs::path &p) {
    auto s = p.u8string();
    return {reinterpret_cast<const char *>(s.data()), s.size()};
}
inline string lower(string s) {
    for (char &c : s)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return s;
}
inline string num(double x) {
    ostringstream o;
    o << setprecision(10) << x;
    return o.str();
}
inline string partName(string name, int n) {
    ostringstream s;
    s << name << "-" << setw(3) << setfill('0') << n << ".pdf";
    return s.str();
}
inline J arr() { return J::array(); }
inline int ceilDiv(int n, int cap) { return (n + cap - 1) / cap; }
inline string str(const J &j, const string &key, string def = "") {
    return j.contains(key) && !j.at(key).is_null() ? j.at(key).get<string>() : def;
}
inline int integer(const J &j, const string &key, int def = 0) {
    return j.contains(key) && !j.at(key).is_null() ? j.at(key).get<int>() : def;
}
// Cut-stack assigns paper by batch. Folding assigns it per physical sheet.
inline int stockId(const J &batch, const J &sheet) {
    return integer(sheet, "stock_id", integer(batch, "stock_id"));
}
struct Size {
    double w, h;
    J json() const { return {w, h}; }
};
const J &schema();
Size dimensions(J paper, string dir = "");
J queryPrinters(const J &request);
string reloadText(const string &reload);
J calibrate(const J &entry);
void applyCalibrations(const J &printer, J &plan);
J checkPrinter(const J &printer, const J &plan);
bool natural(const string &a, const string &b);
IDs positions(const J &pages, int n);
J reorder(const J &j, int n);
J plan(const J &j, int pages);
J paperSettings(const J &spec, const J &parent = nullptr);
void gangThickness(const J &request, J &result);
struct TrimTick {
    double x, y, u, v;
    bool fold;
};
vector<TrimTick> insertTicks(const J &insert);
J selectSheets(const J &p, const J &options);
J documentRequest(const J &j);
} // namespace mp
