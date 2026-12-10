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
// The last position the service knew, from the GPS or the network provider,
// put to two uses: a coarse position to hand the GNSS engine when it starts,
// so it does not search the whole sky blind, and an answer for a request that
// ran out of time before the engine had a fix.

#ifndef _LAST_KNOWN_POSITION_H_
#define _LAST_KNOWN_POSITION_H_

#include <stdint.h>

#include <Position.h>

/* A fix as stored in /var/location; valid is false when there is none */
struct StoredFix {
    bool valid;
    Position position;
    Accuracy accuracy;
};

/*
 * Aiding is given for fixes up to a day old. Older ones are as likely to be
 * from another country as not, and a wrong position the engine believes is
 * worse than none.
 */
#define AIDING_MAX_AGE_MS (24LL * 60 * 60 * 1000)

/*
 * How fast the phone may have moved since the fix: a car on the motorway.
 * The uncertainty handed to the engine grows by this much per second of age,
 * so a fix from an hour ago means "within 180 km", not "here".
 */
#define AIDING_ASSUMED_SPEED_MPS 50.0

/* Below this the engine is told no more precision than a fresh network fix */
#define AIDING_MIN_UNCERTAINTY_M 30.0

/* Past this the position still picks the right satellites, which is all it
 * is for; the engine is not told more than "this region" */
#define AIDING_MAX_UNCERTAINTY_M 100000.0

/*
 * A request that timed out is answered with a fix up to this old. It goes out
 * with its own timestamp and accuracy, so the client can see how old it is.
 */
#define TIMEOUT_FALLBACK_MAX_AGE_MS (30LL * 60 * 1000)

/* A fix younger than this many ms "in the future" is clock jitter */
#define FIX_FUTURE_TOLERANCE_MS (60LL * 1000)

/* The fix stored at path; valid false if none could be read */
StoredFix read_stored_fix(const char *path);

/* Whether fix holds a position: valid, inside the globe, and not the 0,0
 * the service uses for "none" */
bool stored_fix_has_position(const StoredFix &fix);

/* The more recent of two fixes that have a position; null if neither has */
const StoredFix *freshest_fix(const StoredFix &a, const StoredFix &b);

/*
 * The position and uncertainty, in metres, to inject into the GNSS engine
 * from fix at now_ms; false when the fix is too old, from the future, or not
 * a position.
 */
bool aiding_from_fix(const StoredFix &fix, int64_t now_ms,
                     double *latitude, double *longitude, float *uncertainty_m);

/* Whether fix may answer a request that timed out at now_ms */
bool usable_as_timeout_fallback(const StoredFix &fix, int64_t now_ms);

/* Which provider's fixes a request asked for */
enum FixSource {
    FIX_SOURCE_GPS,
    FIX_SOURCE_NETWORK,
    FIX_SOURCE_HYBRID,
};

/*
 * The stored fix a request for source that timed out at now_ms is answered
 * with: the GPS's own for a GPS request, the network provider's for a network
 * request, the more recent for a hybrid one. Null when there is none recent
 * enough. A GPS request is never answered with a network fix: who asks for
 * the GPS asks for its precision.
 */
const StoredFix *timeout_fallback_fix(FixSource source, const StoredFix &gps,
                                      const StoredFix &network, int64_t now_ms);

/* Milliseconds since the epoch, by the system clock */
int64_t current_time_ms();

#endif /* _LAST_KNOWN_POSITION_H_ */
