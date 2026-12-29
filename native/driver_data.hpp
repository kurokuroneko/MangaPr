// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "core.hpp"

namespace mp {
// Windows reports general media, not combinations allowed by the duplex unit.
// Keep private driver labels for review without inferring a printing technology.
struct DriverData {
    int color = -1, duplex = -1;
    pair<int, int> maximum{};
    vector<pair<int, int>> forms; // tenths of a millimetre
    vector<string> media;
    bool standard = false;

    J result(const J &formats) const {
        J printer = J::object(), papers = arr(), names = arr();
        if (color == 0 || color == 1)
            printer["color"] = color == 1;
        if (duplex == 0 || duplex == 1)
            printer["duplex"] = duplex ? "auto" : "manual";

        auto paper = [&](int x, int y) -> J {
            if (x > y)
                swap(x, y);
            if (x < 400 || y > 12000)
                return nullptr;
            J size = J::array({x / 10., y / 10.});
            for (const auto &[key, value] : formats.items())
                if (size == value)
                    return key;
            return size;
        };
        auto [mw, mh] = maximum;
        if (mw > mh)
            swap(mw, mh);
        bool consistent = true;
        set<pair<int, int>> seen;
        for (auto [x, y] : forms) {
            if (x > y)
                swap(x, y);
            if (!seen.emplace(x, y).second)
                continue;
            auto size = paper(x, y);
            if (!size.is_null()) {
                papers.push_back(size);
                if (x > mw || y > mh)
                    consistent = false;
            }
        }
        // DC_MAXEXTENT may only describe custom forms, not every standard form.
        auto maxPaper = paper(mw, mh);
        if (!maxPaper.is_null() && consistent)
            printer["max_paper"] = maxPaper;
        if (!papers.empty() && papers.size() <= 1024)
            printer["papers"] = papers;

        static const map<string, string> aliases = {{"plain", "copy"},
                                                    {"plain paper", "copy"},
                                                    {"普通纸", "copy"},
                                                    {"普通紙", "copy"},
                                                    {"复印纸", "copy"},
                                                    {"普通复印纸", "copy"},
                                                    {"recycled", "recycled"},
                                                    {"recycled paper", "recycled"},
                                                    {"再生纸", "recycled"},
                                                    {"再生紙", "recycled"},
                                                    {"colored paper", "tinted"},
                                                    {"colour paper", "tinted"},
                                                    {"彩色复印纸", "tinted"},
                                                    {"cardstock", "card"},
                                                    {"card stock", "card"},
                                                    {"卡纸", "card"},
                                                    {"牛皮纸", "kraft"},
                                                    {"kraft paper", "kraft"},
                                                    {"双胶纸", "offset"},
                                                    {"inkjet paper", "inkjet"},
                                                    {"喷墨专用纸", "inkjet"},
                                                    {"轻型书纸", "lightweight"},
                                                    {"哑光彩喷纸", "matte-inkjet"},
                                                    {"双面哑光彩喷纸", "duplex-inkjet"},
                                                    {"激光涂布纸", "laser-coated"}};
        set<string> profiles, unique;
        if (standard)
            profiles.insert("copy");
        for (auto name : media) {
            auto start = name.find_first_not_of(" \r\n\t");
            if (start == string::npos)
                continue;
            name = name.substr(start, name.find_last_not_of(" \r\n\t") + 1 - start);
            if (unique.insert(name).second)
                names.push_back(name);
            auto it = aliases.find(lower(name));
            if (it != aliases.end())
                profiles.insert(it->second);
        }
        if (!profiles.empty())
            printer["profiles"] = profiles;
        return {{"printer", printer}, {"media_names", names}};
    }
};
} // namespace mp
