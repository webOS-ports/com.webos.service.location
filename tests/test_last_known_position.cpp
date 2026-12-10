// Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0
//
// The last known position: which stored fix is handed to the GNSS engine when
// it starts, with what uncertainty, and which one answers a request whose
// responseTimeout ran out.

#include <glib.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "Gps_stored_data.h"
#include "LastKnownPosition.h"

namespace {

const int64_t kNow = 1796920758032LL;   // the Q25's fix at 19:39:18 on 10 Dec 2026
const int64_t kSecond = 1000;
const int64_t kMinute = 60 * kSecond;
const int64_t kHour = 60 * kMinute;

StoredFix fix(double latitude, double longitude, double accuracy, int64_t timestamp) {
    StoredFix f{};

    f.valid = true;
    f.position.latitude = latitude;
    f.position.longitude = longitude;
    f.position.timestamp = timestamp;
    f.accuracy.horizAccuracy = accuracy;
    return f;
}

StoredFix none() {
    StoredFix f{};

    return f;
}

}  // namespace

static void test_has_position(void) {
    g_assert_true(stored_fix_has_position(fix(52.15, 5.35, 8, kNow)));
    g_assert_true(stored_fix_has_position(fix(-33.9, -151.2, 8, kNow)));

    g_assert_false(stored_fix_has_position(none()));
    StoredFix invalid = fix(52.15, 5.35, 8, kNow);
    invalid.valid = false;
    g_assert_false(stored_fix_has_position(invalid));

    // the service's "no position"
    g_assert_false(stored_fix_has_position(fix(0, 5.35, 8, kNow)));
    g_assert_false(stored_fix_has_position(fix(52.15, 0, 8, kNow)));
    // off the globe, or not a number
    g_assert_false(stored_fix_has_position(fix(91, 5.35, 8, kNow)));
    g_assert_false(stored_fix_has_position(fix(52.15, -180.5, 8, kNow)));
    g_assert_false(stored_fix_has_position(fix(NAN, 5.35, 8, kNow)));
    g_assert_false(stored_fix_has_position(fix(52.15, INFINITY, 8, kNow)));
    // a fix needs a time
    g_assert_false(stored_fix_has_position(fix(52.15, 5.35, 8, 0)));
}

static void test_freshest(void) {
    StoredFix gps = fix(52.15, 5.35, 8, kNow - 10 * kMinute);
    StoredFix network = fix(52.09, 5.10, 900, kNow - 2 * kMinute);

    g_assert_true(freshest_fix(gps, network) == &network);
    g_assert_true(freshest_fix(network, gps) == &network);

    // the same time: the first, which callers pass the GPS's fix as
    StoredFix sameTime = fix(52.09, 5.10, 900, gps.position.timestamp);
    g_assert_true(freshest_fix(gps, sameTime) == &gps);

    // one without a position does not count, however new
    StoredFix empty = fix(0, 0, 0, kNow);
    g_assert_true(freshest_fix(gps, empty) == &gps);
    g_assert_true(freshest_fix(empty, gps) == &gps);
    g_assert_null(freshest_fix(empty, none()));
}

static void test_aiding(void) {
    double latitude = 0, longitude = 0;
    float uncertainty = 0;

    // a fix from just now: its own place, never more precise than 30 m
    g_assert_true(aiding_from_fix(fix(52.150125, 5.354487, 6.1, kNow), kNow,
                                  &latitude, &longitude, &uncertainty));
    g_assert_cmpfloat(latitude, ==, 52.150125);
    g_assert_cmpfloat(longitude, ==, 5.354487);
    g_assert_cmpfloat(uncertainty, ==, 30.0f);

    // a network fix keeps its own, larger accuracy
    g_assert_true(aiding_from_fix(fix(52.15, 5.35, 900, kNow), kNow,
                                  &latitude, &longitude, &uncertainty));
    g_assert_cmpfloat(uncertainty, ==, 900.0f);

    // ten minutes old: 30 km further at 50 m/s
    g_assert_true(aiding_from_fix(fix(52.15, 5.35, 6.1, kNow - 10 * kMinute), kNow,
                                  &latitude, &longitude, &uncertainty));
    g_assert_cmpfloat_with_epsilon(uncertainty, 30.0 + 50.0 * 600.0, 0.5);

    // overnight: still a hint which satellites are up, at most 100 km
    g_assert_true(aiding_from_fix(fix(52.15, 5.35, 6.1, kNow - 10 * kHour), kNow,
                                  &latitude, &longitude, &uncertainty));
    g_assert_cmpfloat(uncertainty, ==, 100000.0f);

    // a day is the limit
    g_assert_true(aiding_from_fix(fix(52.15, 5.35, 6.1, kNow - 24 * kHour), kNow,
                                  &latitude, &longitude, &uncertainty));
    latitude = 7;
    g_assert_false(aiding_from_fix(fix(52.15, 5.35, 6.1, kNow - 24 * kHour - 1), kNow,
                                   &latitude, &longitude, &uncertainty));
    g_assert_cmpfloat(latitude, ==, 7);

    // clock jitter is now; a fix from well into the future is not believed
    g_assert_true(aiding_from_fix(fix(52.15, 5.35, 6.1, kNow + 30 * kSecond), kNow,
                                  &latitude, &longitude, &uncertainty));
    g_assert_cmpfloat(uncertainty, ==, 30.0f);
    g_assert_false(aiding_from_fix(fix(52.15, 5.35, 6.1, kNow + 2 * kMinute), kNow,
                                   &latitude, &longitude, &uncertainty));

    // an accuracy that is not one is the minimum
    g_assert_true(aiding_from_fix(fix(52.15, 5.35, NAN, kNow), kNow,
                                  &latitude, &longitude, &uncertainty));
    g_assert_cmpfloat(uncertainty, ==, 30.0f);
    g_assert_true(aiding_from_fix(fix(52.15, 5.35, -1, kNow), kNow,
                                  &latitude, &longitude, &uncertainty));
    g_assert_cmpfloat(uncertainty, ==, 30.0f);

    // no position, no aiding
    g_assert_false(aiding_from_fix(none(), kNow, &latitude, &longitude, &uncertainty));
    g_assert_false(aiding_from_fix(fix(52.15, 5.35, 6.1, kNow), kNow, NULL, &longitude, &uncertainty));
}

static void test_timeout_fallback(void) {
    StoredFix gps = fix(52.150125, 5.354487, 6.1, kNow - 5 * kMinute);
    StoredFix network = fix(52.1501, 5.3545, 900, kNow - 1 * kMinute);

    // a GPS request: the GPS's fix, even with a newer network one
    g_assert_true(timeout_fallback_fix(FIX_SOURCE_GPS, gps, network, kNow) == &gps);
    // a network request: the network's
    g_assert_true(timeout_fallback_fix(FIX_SOURCE_NETWORK, gps, network, kNow) == &network);
    // hybrid: the newer
    g_assert_true(timeout_fallback_fix(FIX_SOURCE_HYBRID, gps, network, kNow) == &network);

    // a GPS request never gets a network fix, however old its own
    StoredFix oldGps = fix(52.15, 5.35, 6.1, kNow - 31 * kMinute);
    g_assert_null(timeout_fallback_fix(FIX_SOURCE_GPS, oldGps, network, kNow));
    g_assert_null(timeout_fallback_fix(FIX_SOURCE_GPS, none(), network, kNow));
    g_assert_true(timeout_fallback_fix(FIX_SOURCE_HYBRID, oldGps, network, kNow) == &network);

    // half an hour is the limit
    StoredFix limit = fix(52.15, 5.35, 6.1, kNow - 30 * kMinute);
    g_assert_true(timeout_fallback_fix(FIX_SOURCE_GPS, limit, none(), kNow) == &limit);
    g_assert_null(timeout_fallback_fix(FIX_SOURCE_HYBRID, oldGps, none(), kNow));

    // nothing from the future
    StoredFix future = fix(52.15, 5.35, 6.1, kNow + 5 * kMinute);
    g_assert_null(timeout_fallback_fix(FIX_SOURCE_GPS, future, none(), kNow));
    g_assert_null(timeout_fallback_fix(FIX_SOURCE_HYBRID, none(), none(), kNow));
}

// What GPSNyxInterface and the GPS provider store is what is read back
static void test_read_stored_fix(void) {
    gchar *dir = g_dir_make_tmp("lastknown-XXXXXX", NULL);
    g_assert_nonnull(dir);
    gchar *path = g_build_filename(dir, "location_gps.xml", NULL);

    StoredFix missing = read_stored_fix(path);
    g_assert_false(missing.valid);
    g_assert_false(stored_fix_has_position(missing));

    set_store_position(kNow, 52.150125, 5.3544867, 65.7, 0, 136.56, 6.1, 45.7, path);
    StoredFix stored = read_stored_fix(path);
    g_assert_true(stored.valid);
    g_assert_true(stored_fix_has_position(stored));
    g_assert_cmpint(stored.position.timestamp, ==, kNow);
    g_assert_cmpfloat_with_epsilon(stored.position.latitude, 52.150125, 1e-7);
    g_assert_cmpfloat_with_epsilon(stored.position.longitude, 5.3544867, 1e-7);
    g_assert_cmpfloat_with_epsilon(stored.accuracy.horizAccuracy, 6.1, 1e-6);


    g_remove(path);
    g_rmdir(dir);
    g_free(path);
    g_free(dir);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/lastknown/has_position", test_has_position);
    g_test_add_func("/lastknown/freshest", test_freshest);
    g_test_add_func("/lastknown/aiding", test_aiding);
    g_test_add_func("/lastknown/timeout_fallback", test_timeout_fallback);
    g_test_add_func("/lastknown/read_stored_fix", test_read_stored_fix);

    return g_test_run();
}
