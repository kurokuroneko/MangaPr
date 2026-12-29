// SPDX-License-Identifier: AGPL-3.0-only
#include "driver_data.hpp"

int main() {
    using namespace mp;
    const J formats = {{"A4", {210, 297}}, {"Letter", {215.9, 279.4}}};
    DriverData data;
    require(data.result(formats)["printer"].empty(), "unknown values must be absent");
    data.color = 0;
    data.duplex = 1;
    data.maximum = {2970, 2100};
    data.forms = {{2100, 2970}, {2970, 2100}, {1425, 1000}, {0, 0}, {12001, 1000}};
    data.media = {"普通纸", "Recycled Paper ", "Unknown glossy", "普通纸"};
    const auto result = data.result(formats);
    const J expected = {{"color", false},
                        {"duplex", "auto"},
                        {"max_paper", "A4"},
                        {"papers", {"A4", {100, 142.5}}},
                        {"profiles", {"copy", "recycled"}}};
    require(result["printer"] == expected, result.dump());
    require(result["media_names"].size() == 3, "preserve unique driver labels");
    data.duplex = 0;
    data.color = 1;
    data.forms = {{2159, 2794}};
    data.media = {"无法映射的相纸"};
    auto manual = data.result(formats)["printer"];
    require(manual["duplex"] == "manual" && manual["color"] == true, "capability flags");
    require(!manual.contains("max_paper") && manual["papers"][0] == "Letter", "invalid maximum");
    require(!manual.contains("profiles") && !manual.contains("duplex_papers"), "unknown media");
    data.standard = true;
    require(data.result(formats)["printer"]["profiles"][0] == "copy", "standard medium");
}
