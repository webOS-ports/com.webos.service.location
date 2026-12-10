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

#include <math.h>
#include <sys/time.h>

#include <Location.h>
#include <Gps_stored_data.h>
#include <LastKnownPosition.h>

StoredFix read_stored_fix(const char *path) {
    StoredFix fix{};

    fix.valid = (get_stored_position(&fix.position, &fix.accuracy, path) == ERROR_NONE);
    return fix;
}

bool stored_fix_has_position(const StoredFix &fix) {
    if (!fix.valid)
        return false;

    const double lat = fix.position.latitude;
    const double lon = fix.position.longitude;

    if (!isfinite(lat) || !isfinite(lon))
        return false;
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0)
        return false;

    /* The service's own test for "no position": getCachedPosition and the
     * replies built from a provider's last fix all treat a zero as none */
    if (lat == 0.0 || lon == 0.0)
        return false;

    return fix.position.timestamp > 0;
}

const StoredFix *freshest_fix(const StoredFix &a, const StoredFix &b) {
    const bool haveA = stored_fix_has_position(a);
    const bool haveB = stored_fix_has_position(b);

    if (haveA && haveB)
        return a.position.timestamp >= b.position.timestamp ? &a : &b;
    if (haveA)
        return &a;
    if (haveB)
        return &b;
    return nullptr;
}

/* The fix's age at now_ms, or -1 if it is from the future beyond jitter */
static int64_t fix_age_ms(const StoredFix &fix, int64_t now_ms) {
    const int64_t age = now_ms - fix.position.timestamp;

    if (age < -FIX_FUTURE_TOLERANCE_MS)
        return -1;
    return age < 0 ? 0 : age;
}

bool aiding_from_fix(const StoredFix &fix, int64_t now_ms,
                     double *latitude, double *longitude, float *uncertainty_m) {
    if (!latitude || !longitude || !uncertainty_m || !stored_fix_has_position(fix))
        return false;

    const int64_t age = fix_age_ms(fix, now_ms);
    if (age < 0 || age > AIDING_MAX_AGE_MS)
        return false;

    double accuracy = fix.accuracy.horizAccuracy;
    if (!isfinite(accuracy) || accuracy < AIDING_MIN_UNCERTAINTY_M)
        accuracy = AIDING_MIN_UNCERTAINTY_M;

    double uncertainty = accuracy + AIDING_ASSUMED_SPEED_MPS * ((double) age / 1000.0);
    if (uncertainty > AIDING_MAX_UNCERTAINTY_M)
        uncertainty = AIDING_MAX_UNCERTAINTY_M;

    *latitude = fix.position.latitude;
    *longitude = fix.position.longitude;
    *uncertainty_m = (float) uncertainty;
    return true;
}

bool usable_as_timeout_fallback(const StoredFix &fix, int64_t now_ms) {
    if (!stored_fix_has_position(fix))
        return false;

    const int64_t age = fix_age_ms(fix, now_ms);
    return age >= 0 && age <= TIMEOUT_FALLBACK_MAX_AGE_MS;
}

const StoredFix *timeout_fallback_fix(FixSource source, const StoredFix &gps,
                                      const StoredFix &network, int64_t now_ms) {
    const StoredFix *fix = nullptr;

    switch (source) {
        case FIX_SOURCE_GPS:
            fix = &gps;
            break;
        case FIX_SOURCE_NETWORK:
            fix = &network;
            break;
        case FIX_SOURCE_HYBRID:
            fix = freshest_fix(gps, network);
            break;
    }

    if (!fix || !usable_as_timeout_fallback(*fix, now_ms))
        return nullptr;
    return fix;
}

int64_t current_time_ms() {
    struct timeval tv;

    gettimeofday(&tv, nullptr);
    return (int64_t) tv.tv_sec * 1000LL + tv.tv_usec / 1000;
}
