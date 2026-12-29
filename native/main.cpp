// SPDX-License-Identifier: AGPL-3.0-only
#include "core.hpp"
#include "schema.hpp"
#include <charconv>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#endif
namespace mp {
const J &schema() {
    static const J data = J::parse(schema_text);
    return data;
}

// Interpret the constraints used by the v1 request schema. The very same
// embedded schema is returned to callers, including command-specific defaults.
void validate(J &v, const J &rule, const string &field) {
    const auto &root = schema()["request_schema"];
    auto resolve = [&](string ref) -> const J & { return root.at(J::json_pointer(ref.substr(1))); };
    if (rule.contains("$ref"))
        return validate(v, resolve(rule["$ref"]), field);
    if (rule.contains("discriminator")) {
        auto &d = rule["discriminator"];
        string key = d["propertyName"];
        auto tag = v.is_object() ? str(v, key) : "";
        require(d["mapping"].contains(tag), "invalid " + key);
        return validate(v, resolve(d["mapping"][tag]), field);
    }
    if (rule.contains("anyOf")) {
        for (auto &option : rule["anyOf"]) {
            try {
                validate(v, option, field);
                return;
            } catch (const Failure &) {
            }
        }
        throw Failure("invalid " + field);
    }
    auto bad = "invalid " + field;
    if (rule.contains("const"))
        require(v == rule["const"], bad);
    if (rule.contains("enum"))
        require(find(rule["enum"].begin(), rule["enum"].end(), v) != rule["enum"].end(), bad);
    string type = str(rule, "type");
    if (type == "object") {
        require(v.is_object(), bad);
        auto &props = rule.at("properties");
        for (auto &[k, t] : v.items())
            require(props.contains(k), "unknown field " + k);
        for (auto &key : rule.value("required", arr()))
            require(v.contains(key.get<string>()), "missing " + key.get<string>());
        for (auto &[k, p] : props.items()) {
            if (v.contains(k))
                validate(v[k], p, k);
            else if (p.contains("default") && !p["default"].is_null())
                v[k] = p["default"];
            else if (str(p, "type") == "array")
                v[k] = arr();
        }
    } else if (type == "array") {
        require(v.is_array() && v.size() >= rule.value("minItems", 0u) &&
                    v.size() <= rule.value("maxItems", 10000u),
                bad);
        for (auto &value : v)
            validate(value, rule.at("items"), field);
    } else if (type == "null")
        require(v.is_null(), bad);
    else if (type == "boolean")
        require(v.is_boolean(), bad);
    else if (type == "string") {
        require(v.is_string(), bad);
        auto &s = v.get_ref<const string &>();
        size_t n = count_if(s.begin(), s.end(), [](unsigned char c) { return (c & 192) != 128; });
        require(n >= rule.value("minLength", 0u) && n <= rule.value("maxLength", UINT_MAX), bad);
        if (rule.contains("pattern"))
            require(s.find_first_of("\r\n") == string::npos, bad);
    } else if (type == "number" || type == "integer") {
        require(type == "integer" ? v.is_number_integer() : v.is_number(), bad);
        double x = v.get<double>();
        require(isfinite(x) && x >= rule.value("minimum", -1.7976931348623157e308) &&
                    x <= rule.value("maximum", 1.7976931348623157e308),
                bad);
        if (rule.contains("exclusiveMinimum"))
            require(x > rule["exclusiveMinimum"].get<double>(), bad);
        if (rule.contains("exclusiveMaximum"))
            require(x < rule["exclusiveMaximum"].get<double>(), bad);
    }
}
bool natural(const string &a, const string &b) {
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    size_t i = 0, k = 0;
    while (i < a.size() && k < b.size()) {
        if (digit(a[i]) && digit(b[k])) {
            auto x = i, y = k;
            while (i < a.size() && digit(a[i]))
                i++;
            while (k < b.size() && digit(b[k]))
                k++;
            while (x < i && a[x] == '0')
                x++;
            while (y < k && b[y] == '0')
                y++;
            if (i - x != k - y)
                return i - x < k - y;
            if (auto c = a.compare(x, i - x, b, y, k - y))
                return c < 0;
        } else {
            if (digit(a[i]) != digit(b[k]))
                return digit(a[i]);
            auto x = tolower((unsigned char)a[i++]), y = tolower((unsigned char)b[k++]);
            if (x != y)
                return x < y;
        }
    }
    if (i < a.size() || k < b.size())
        return i == a.size();
    return a < b;
}
struct InvalidField : Failure {
    using Failure::Failure;
};
J execute(J j) {
    if (j.is_object() && j.contains("imposition") && j["imposition"].is_string()) {
        const auto mode = str(j, "imposition");
        if (mode == "signature" || mode == "mini-zine") {
            if (!j.contains("rows"))
                j["rows"] = mode == "signature" ? 1 : 2;
            if (!j.contains("cols"))
                j["cols"] = mode == "signature" ? 2 : 4;
            if (!j.contains("orientation"))
                j["orientation"] = "landscape";
            if (!j.contains("flip"))
                j["flip"] = "short";
        }
    }
    try {
        validate(j, schema()["request_schema"], "request");
    } catch (const Failure &e) {
        throw InvalidField(e.what());
    }
    string cmd = j["command"];
    if (cmd == "schema") {
        J info = schema();
        info["cli_version"] = MANGAPR_VERSION;
        info["protocol_version"] = 1;
        info["response_schema"] = J::parse(response_text);
#ifdef _WIN32
        info["windows_printers"] = true;
#else
        info["windows_printers"] = false;
#endif
        return info;
    }
    if (cmd == "calibrate" && !j.contains("output"))
        return calibrate(j.at("calibration"));
    if (cmd == "printers")
        return queryPrinters(j);
    if (cmd == "sort") {
        auto names = j["names"].get<vector<string>>();
        IDs ids(names.size());
        iota(ids.begin(), ids.end(), 1);
        stable_sort(ids.begin(), ids.end(),
                    [&](int a, int b) { return natural(names[a - 1], names[b - 1]); });
        return {{"order", ids}};
    }
    if (cmd == "reorder")
        return reorder(j, integer(j, "pages", j["order"].size()));
    if (cmd == "plan" || cmd == "export") {
        require(bool(integer(j, "pages")) != !str(j, "input").empty(),
                "provide exactly one of input or pages");
        if (cmd == "plan" && str(j, "input").empty())
            return plan(j, j["pages"]);
    }
    return documentRequest(j);
}
J readJson(string filename) {
    ifstream file(pathOf(filename), ios::binary);
    if (!file)
        ioerror("cannot open " + filename);
    return J::parse(file);
}
int parseInt(const string &s) {
    int v;
    auto [end, ec] = from_chars(s.data(), s.data() + s.size(), v);
    require(ec == errc{} && end == s.data() + s.size(), "invalid integer " + s);
    return v;
}
double number(const string &s) {
    double v;
    auto [end, ec] = from_chars(s.data(), s.data() + s.size(), v);
    require(ec == errc{} && end == s.data() + s.size() && isfinite(v), "invalid number " + s);
    return v;
}
J arguments(const vector<string> &args) {
    auto cmd = args.at(1);
    if (cmd == "run") {
        require(args.size() <= 3, "expected run [file|-]");
        return args.size() == 2 || args[2] == "-" ? J::parse(cin) : readJson(args[2]);
    }
    J j = {{"command", cmd}};
    if (cmd == "sort") {
        j["names"] = vector<string>(args.begin() + 2, args.end());
        return j;
    }
    static const set<string> flags = {"cut_marks", "overwrite", "names", "geometry",
                                      "color", "animation", "allow_printer_access"};
    static const set<string> integers = {"rows", "cols",  "batch_size", "pages",
                                         "page", "sheet", "max_edge"};
    static const set<string> files = {"specials", "stocks", "print_rules", "books"};
    J spreads = arr();
    for (size_t i = 2; i < args.size(); i++) {
        auto arg = args[i];
        require(arg.starts_with("--"), "expected option: " + arg);
        auto eq = arg.find('=');
        string key = arg.substr(2, eq - 2);
        replace(key.begin(), key.end(), '-', '_');
        require(key != "command" && key != "moves", "invalid option " + arg);
        if (key == "remaining" || key == "sheet_marks") {
            require(eq == string::npos, "unexpected flag value");
            j["subset"][key] = true;
            continue;
        }
        if (flags.contains(key)) {
            require(eq == string::npos, "unexpected flag value");
            j[key] = true;
            continue;
        }
        require(eq != string::npos || i + 1 < args.size(), "missing argument for " + arg);
        string s = eq == string::npos ? args[++i] : arg.substr(eq + 1);
        if (key == "sheets" || key == "side" || key == "mark")
            j["subset"][key] = s;
        else if (key == "chunk_size")
            j["subset"][key]=parseInt(s);
        else if (key == "completed" || key == "recovery")
            j["subset"][key] = readJson(s);
        else if (integers.contains(key))
            j[key] = parseInt(s);
        else if (key == "printer" || key == "calibration")
            j[key] = readJson(s);
        else if (files.contains(key)) {
            j[key] = readJson(s);
            require(j[key].is_array(), "expected JSON array");
        } else if (key == "gap_mm" || key == "edge_mm" || key == "margin_mm" || key == "gutter_mm" || key == "thickness_mm" || key == "gsm")
            j[key] = number(s);
        else if (key == "move") {
            auto p = s.rfind(':');
            require(p != string::npos, "expected positions:target");
            j["moves"].push_back({{"pages", s.substr(0, p)}, {"to", parseInt(s.substr(p + 1))}});
        } else if (key == "order" || key == "signature_breaks") {
            if (key == "signature_breaks")
                require(!s.empty() && s.back() != ',', "expected comma separated positions");
            j[key] = arr();
            istringstream in(s);
            string part;
            while (getline(in, part, ','))
                j[key].push_back(parseInt(part));
        } else if (key == "spread")
            spreads.push_back({{"kind", "spread"}, {"source", parseInt(s)}});
        else if (key == "copy_grid") {
            auto p = s.find_first_of("xX");
            require(p != string::npos, "expected ROWSxCOLS");
            j[key] = {parseInt(s.substr(0, p)), parseInt(s.substr(p + 1))};
        } else if (key == "leaf_mm" || (key == "paper" && s.find_first_of("xX") != string::npos)) {
            auto p = s.find_first_of("xX");
            require(p != string::npos, "expected WIDTHxHEIGHT");
            j[key] = {number(s.substr(0, p)), number(s.substr(p + 1))};
        } else
            j[key] = s;
    }
    for (auto &r : spreads)
        j["specials"].push_back(r);
    return j;
}
template <class F> int respond(F input) {
    J response = {{"version", 1}, {"ok", false}};
    int status = 0;
    auto fail = [&](string code, string msg, int s) {
        response["error"] = {{"code", code}, {"message", msg}};
        status = s;
    };
    try {
        auto request = input();
        auto command = request.is_object() && request.contains("command") &&
                               request["command"].is_string()
                           ? str(request, "command")
                           : string();
        auto result = execute(std::move(request));
        response["command"] = command;
        response["ok"] = true;
        response["result"] = std::move(result);
    } catch (const InvalidField &e) {
        fail(e.code, "request does not match schema", e.status);
        response["error"]["fields"] =
            J::array({J{{"type", "value_error"}, {"loc", arr()}, {"msg", e.what()}}});
    } catch (const Failure &e) {
        fail(e.code, e.what(), e.status);
    } catch (const fs::filesystem_error &e) {
        fail("file_error", e.what(), 3);
    } catch (const J::exception &e) {
        fail("invalid_request", e.what(), 2);
    } catch (const exception &e) {
        fail("processing_error", e.what(), 4);
    }
    cout << response.dump(-1, ' ', false, J::error_handler_t::replace) << '\n' << flush;
    return status;
}
int run(vector<string> args) {
    if (args.size() < 2 || args[1] == "--help" || args[1] == "-h" ||
        (args.size() > 2 && args[2] == "--help")) {
        cout
            << "MangaPr C++  |  schema, printers, calibrate, sort, reorder, inspect, thumbnail, plan, export, gang, proof, "
               "run, stdio\n"
#ifdef MANGAPR_WITH_GUI
               "mangapr gui [--no-browser]\n"
#endif
               "mangapr run [request.json|-]  |  mangapr stdio (one UTF-8 JSON per line)\n"
               "mangapr calibrate --calibration FILE [--test feed|area|register|verify --output FILE.pdf]\n"
               "mangapr printers --allow-printer-access [--device NAME [--paper A4]]  (Windows, ask first)\n"
               "mangapr inspect --input book.pdf [--names --geometry --color]\n"
               "mangapr thumbnail --input book.cbz --page 1 [--max-edge 960]\n"
               "mangapr plan|export --pages N | --input FILE [--paper A4 --rows 2 --cols 2 --flip "
               "long]\n"
               "  [--leaf-mm 105x148 --stocks FILE --specials FILE --print-rules FILE --move 2:5]\n"
               "  [--imposition cut-stack|signature|cut-fold|quarto|mini-zine --batch-size N]\n"
               "  --copy-grid ROWSxCOLS for identical copies per sheet (also proof)\n"
               "  plan/export --signature-mode fixed|balanced|custom --signature-breaks 12,28\n"
               "  cut-fold: nest two strips. quarto: cross-fold. mini-zine: one-sided, center slit.\n"
               "  --creep auto|off for signature and cut-fold (default auto)\n"
               "  [--paper-profile TYPE] [--gsm G] [--thickness-mm MM] [--printer FILE] (see schema)\n"
               "  plan --animation for folding frames; signature --signature-padding center|end\n"
               "  signature: 1x2, outside first, N sheets per signature (0 = one booklet)\n"
               "  plan [--detail first|all|summary --sheet N]  export --output FILE [--cut-marks "
               "--overwrite]\n"
               "  plan/export/gang [--sheets 2,5-7] [--side both|front|back] [--completed FILE]\n"
               "              [--chunk-size N] [--sheet-marks] [--recovery FILE]\n"
               "              [--remaining] [--mark printed|pending] (global physical sheets)\n"
               "mangapr gang --books books.json [--stocks supplies.json] [--paper A4 --flip long --gap-mm 0 --edge-mm 0 --output books.zip]\n"
               "mangapr proof --output FILE.pdf  |  mangapr schema for versions, request/response schemas and examples\n";
        return 0;
    }
    if (args[1] == "--version") {
        cout << "MangaPr " MANGAPR_VERSION " (C++20)\n";
        return 0;
    }
    if (args[1] == "stdio" && args.size() == 2) {
        string line;
        while (getline(cin, line))
            respond([&] { return J::parse(line); });
        return 0;
    }
    return respond([&] {
        try {
            return arguments(args);
        } catch (const Failure &e) {
            if (e.status != 2 || args[1] == "run")
                throw;
            throw Failure(e.what(), "invalid_arguments");
        }
    });
}
} // namespace mp
#ifdef _WIN32
#ifdef MANGAPR_WITH_GUI
int launchGui(const std::vector<std::string> &args);
#endif
int wmain(int argc, wchar_t **argv) {
    using namespace mp;
    struct Console {
        UINT output = GetConsoleOutputCP(), input = GetConsoleCP();
        Console() {
            if (_isatty(_fileno(stdout)))
                SetConsoleOutputCP(CP_UTF8);
            else
                output = 0;
            if (_isatty(_fileno(stdin)))
                SetConsoleCP(CP_UTF8);
            else
                input = 0;
        }
        ~Console() {
            if (output)
                SetConsoleOutputCP(output);
            if (input)
                SetConsoleCP(input);
        }
    } console;
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
    vector<string> args;
    for (int i = 0; i < argc; i++)
        args.push_back(utf8(fs::path(argv[i])));
#ifdef MANGAPR_WITH_GUI
    if (argc > 1 && args[1] == "gui")
        return launchGui(args);
#endif
    return run(args);
}
#else
int main(int argc, char **argv) {
    return mp::run({argv, argv + argc});
}
#endif
