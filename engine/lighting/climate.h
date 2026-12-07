#ifndef CLIMATE_H
#define CLIMATE_H

#include "city/json.h"

#include <string>


// A place's measured sunshine, to calibrate the clear-sky models with (see solar_yield.h).

// A place's measured climate: global and diffuse irradiation on level ground, kWh/m^2 for each
// month, from satellite records (PVGIS). With `known` false, the clear sky is used as it is.
struct sky_climate {
    bool   known = false;
    double ghi[12] = {};  // Global horizontal irradiation, January to December
    double dhi[12] = {};  // The diffuse part of it
    std::string source;   // For reports: where the numbers came from

    // Only yearly totals known: spread over the months in proportion to the clear sky, which
    // keeps the clear sky's seasons and fixes the year's total and its diffuse share.
    bool yearly_only = false;

    double yearly_ghi() const { double s = 0; for (double v : ghi) s += v; return s; }
    double yearly_dhi() const { double s = 0; for (double v : dhi) s += v; return s; }

    static sky_climate yearly(double ghi_total, double dhi_total, const std::string& source) {
        sky_climate c;
        c.known = true;
        c.yearly_only = true;
        c.ghi[0] = ghi_total;
        c.dhi[0] = dhi_total;
        c.source = source;
        return c;
    }
};

inline int month_of_day(int day_of_year) {
    static const int month_end[12] = {31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365};
    for (int m = 0; m < 12; m++)
        if (day_of_year <= month_end[m]) return m;
    return 11;
}

// Reads a PVGIS "monthly radiation" response (the MRcalc tool, with horirrad=1 and d2g=1):
// for every month of every year, global horizontal irradiation H(h)_m and the diffuse share
// Kd. The years are averaged.
inline bool parse_pvgis_monthly(const std::string& text, sky_climate& out, std::string& error) {
    json_value doc;
    if (!json_value::parse(text, doc)) {
        error = "PVGIS did not answer with JSON";
        return false;
    }
    const json_value* outputs = doc.find("outputs");
    const json_value* monthly = outputs ? outputs->find("monthly") : nullptr;
    if (!monthly || !monthly->is_array() || monthly->items().empty()) {
        const std::string message = doc.string_or("message");
        error = message.empty() ? "no monthly data in the PVGIS response" : "PVGIS: " + message;
        return false;
    }
    sky_climate c;
    int count[12] = {};
    for (const json_value& row : monthly->items()) {
        const int m = int(row.number_or("month", 0)) - 1;
        const double ghi = row.number_or("H(h)_m", -1), kd = row.number_or("Kd", -1);
        if (m < 0 || m > 11 || ghi < 0 || kd < 0) continue;
        c.ghi[m] += ghi;
        c.dhi[m] += ghi * kd;
        count[m]++;
    }
    for (int m = 0; m < 12; m++) {
        if (count[m] == 0) {
            error = "PVGIS data is missing a month";
            return false;
        }
        c.ghi[m] /= count[m];
        c.dhi[m] /= count[m];
    }
    c.known = true;
    const json_value* inputs = doc.find("inputs");
    const json_value* meteo = inputs ? inputs->find("meteo_data") : nullptr;
    c.source = "PVGIS " + (meteo ? meteo->string_or("radiation_db", "") : std::string());
    out = c;
    return true;
}

#endif
