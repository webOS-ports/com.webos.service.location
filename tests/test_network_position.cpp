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
// NetworkPositionProvider's last-fix handling, driven through the real
// processRequest() and handleResponse(). A request that arrives while another
// is running is answered from the last fix; before the first fix that fix is
// all zeroes and went out as a successful position at 0, 0, and the fix's time
// was never stored, so an old position was stamped as new.

#include <glib.h>

#include <cstring>

#include <pbnjson.h>

#include "NetworkPositionProvider.h"
#include "NetworkRequestManager.h"

namespace {

class FakeCallbacks : public ILocationCallbacks {
public:
    int calls = 0;
    ErrorCodes lastError = ERROR_NONE;
    GeoLocation last;

    void getLocationUpdateCb(GeoLocation& location, ErrorCodes errCode,
            HandlerTypes type) override {
        ++calls;
        lastError = errCode;
        last = location;
    }
    void getNmeaDataCb(long long, char *, int) override {}
    void getGpsStatusCb(int) override {}
    void getGpsSatelliteDataCb(Satellite *) override {}
    void nfwNotifyCb(nyx_gps_nfw_notification_t *) override {}
    void geofenceAddCb(int32_t, int32_t, gpointer) override {}
    void geofenceRemoveCb(int32_t, int32_t, gpointer) override {}
    void geofencePauseCb(int32_t, int32_t, gpointer) override {}
    void geofenceResumeCb(int32_t, int32_t, gpointer) override {}
    void geofenceBreachCb(int32_t, int32_t, int64_t, double, double, gpointer) override {}
    void geofenceStatusCb(int32_t, Position *, Accuracy *, gpointer) override {}
};

}  // namespace

// Reaches the provider's private state and handlers; see the friend
// declaration in NetworkPositionProvider.h.
class NetworkPositionProviderTest {
public:
    // Enabled, with a request already running - what processRequest() sees
    // for a second client while a Wi-Fi scan or query is outstanding.
    static void startRequest(NetworkPositionProvider& provider) {
        provider.mEnabled = true;
        provider.mProcessRequestInProgress = true;
    }

    static void setLastFix(NetworkPositionProvider& provider, double latitude,
                           double longitude, double accuracy, int64_t timestamp) {
        provider.mPositionData.lastLatitude = latitude;
        provider.mPositionData.lastLongitude = longitude;
        provider.mPositionData.lastAccuracy = accuracy;
        provider.mPositionData.lastTimeStamp = timestamp;
    }

    static void setFixBackend(NetworkPositionProvider& provider, NetworkLocationBackend backend) {
        provider.mFixBackend = backend;
    }

    static int64_t lastTimeStamp(const NetworkPositionProvider& provider) {
        return provider.mPositionData.lastTimeStamp;
    }

    static void setLastTimeStamp(NetworkPositionProvider& provider, int64_t timestamp) {
        provider.mPositionData.lastTimeStamp = timestamp;
    }

    // The "data" of a com.webos.service.telephony/getCellInfo reply, as
    // NetworkData::cellDataCb hands it on, with no Wi-Fi to combine it with.
    static void cellData(NetworkPositionProvider& provider, const char *data) {
        provider.Handle_TelephonyNotification(true);
        provider.mPositionData.cellInfo = g_strdup(data);
    }

    // The body that would be posted to beaconDB; NULL for none. g_free it.
    static char *cellQuery(NetworkPositionProvider& provider) {
        return provider.createCellQuery();
    }

    // As cellQuery, after getCellInfo told of another cell.
    static char *cellQueryAfter(NetworkPositionProvider& provider, const char *data) {
        g_free(provider.mPositionData.cellInfo);
        provider.mPositionData.cellInfo = g_strdup(data);
        return provider.createCellQuery();
    }

    // An HTTP 200 answer from the geolocation server with |body|, as the
    // request manager hands it over. handleResponse() frees the task.
    static void respond(NetworkPositionProvider& provider, const char *body, long status = 200) {
        HttpReqTask *task = loc_create_http_task(NULL, 0, NULL, &provider);
        g_assert_nonnull(task);
        task->curlDesc.httpResponseCode = status;
        task->responseData = g_strdup(body);
        task->responseSize = strlen(body);
        provider.handleResponse(task);
    }
};

static PositionRequest positionRequest() {
    return PositionRequest("network", POSITION_CMD);
}

static const char kFix[] =
        "{\"location\":{\"lat\":52.3731,\"lng\":4.8922},\"accuracy\":30.0}";

// The empty fix: a second client while the first request runs, with nothing
// fixed yet, must get nothing now - the running request answers it later.
static void test_no_fix_yet_reports_nothing(void) {
    NetworkPositionProvider provider(NULL);
    FakeCallbacks callbacks;
    provider.setCallback(&callbacks);
    NetworkPositionProviderTest::startRequest(provider);

    provider.processRequest(positionRequest());

    g_assert_cmpint(callbacks.calls, ==, 0);
}

// With a fix in hand the second client gets it at once, stamped with the time
// of that fix, not 0 (which the reply turns into "now").
static void test_last_fix_reported_with_its_time(void) {
    NetworkPositionProvider provider(NULL);
    FakeCallbacks callbacks;
    provider.setCallback(&callbacks);
    NetworkPositionProviderTest::startRequest(provider);
    NetworkPositionProviderTest::setLastFix(provider, 48.8584, 2.2945, 25.0,
                                            1700000000123LL);

    provider.processRequest(positionRequest());

    g_assert_cmpint(callbacks.calls, ==, 1);
    g_assert_cmpint(callbacks.lastError, ==, ERROR_NONE);
    g_assert_cmpfloat(callbacks.last.getLatitude(), ==, 48.8584);
    g_assert_cmpfloat(callbacks.last.getLongitude(), ==, 2.2945);
    g_assert_cmpfloat(callbacks.last.getHorizontalAccuracy(), ==, 25.0);
    g_assert_cmpfloat(callbacks.last.getTimeStamp(), ==, 1700000000123.0);
}

// A fix from the server is kept with its time, so the next second client is
// handed that fix and that time.
static void test_server_fix_keeps_its_time(void) {
    NetworkPositionProvider provider(NULL);
    FakeCallbacks callbacks;
    provider.setCallback(&callbacks);

    gint64 before = g_get_real_time() / 1000;
    NetworkPositionProviderTest::respond(provider, kFix);

    g_assert_cmpint(callbacks.calls, ==, 1);
    g_assert_cmpint(callbacks.lastError, ==, ERROR_NONE);
    int64_t stored = NetworkPositionProviderTest::lastTimeStamp(provider);
    g_assert_cmpint(stored, >=, before);
    g_assert_cmpfloat(callbacks.last.getTimeStamp(), ==, (double) stored);

    NetworkPositionProviderTest::startRequest(provider);
    provider.processRequest(positionRequest());
    g_assert_cmpint(callbacks.calls, ==, 2);
    // Parsed from text, so not exact: under valgrind it differs from the
    // literal in the last bit.
    g_assert_cmpfloat_with_epsilon(callbacks.last.getLatitude(), 52.3731, 1e-9);
    g_assert_cmpfloat(callbacks.last.getTimeStamp(), ==, (double) stored);
}

// The same fix again is not reported again, but it is as recent as the answer
// that confirmed it.
static void test_confirmed_fix_is_refreshed(void) {
    NetworkPositionProvider provider(NULL);
    FakeCallbacks callbacks;
    provider.setCallback(&callbacks);
    NetworkPositionProviderTest::respond(provider, kFix);
    g_assert_cmpint(callbacks.calls, ==, 1);

    // As if the fix were an hour old. Only the time changes: the position
    // stays exactly as parsed.
    int64_t old = NetworkPositionProviderTest::lastTimeStamp(provider) - 3600000;
    NetworkPositionProviderTest::setLastTimeStamp(provider, old);

    NetworkPositionProviderTest::respond(provider, kFix);

    g_assert_cmpint(callbacks.calls, ==, 1);
    g_assert_cmpint(NetworkPositionProviderTest::lastTimeStamp(provider), >, old);
}

// beaconDB (and the Ichnaea API it follows) answers 404 with an error body
// when it cannot place the access points: an error, and no fix kept.
static const char kNotFound[] =
        "{\"error\":{\"errors\":[{\"domain\":\"geolocation\",\"reason\":\"notFound\","
        "\"message\":\"Not found\"}],\"code\":404,\"message\":\"Not found\"}}";

static void test_not_found_is_no_fix(void) {
    NetworkPositionProvider provider(NULL);
    FakeCallbacks callbacks;
    provider.setCallback(&callbacks);

    NetworkPositionProviderTest::respond(provider, kNotFound, 404);

    g_assert_cmpint(callbacks.calls, ==, 1);
    g_assert_cmpint(callbacks.lastError, !=, ERROR_NONE);
    g_assert_cmpint(NetworkPositionProviderTest::lastTimeStamp(provider), ==, 0);
}

// A 200 whose body has no position is no fix either; it used to come out as a
// successful one at 0, 0.
static void test_reply_without_position_is_no_fix(void) {
    NetworkPositionProvider provider(NULL);
    FakeCallbacks callbacks;
    provider.setCallback(&callbacks);

    NetworkPositionProviderTest::respond(provider, "{\"accuracy\":30.0}");
    NetworkPositionProviderTest::respond(provider, "{\"location\":{\"lat\":52.1},\"accuracy\":30.0}");

    g_assert_cmpint(callbacks.calls, ==, 0);
    g_assert_cmpint(NetworkPositionProviderTest::lastTimeStamp(provider), ==, 0);
}

// No accuracy in the reply is still a position, with accuracy 0.
static void test_position_without_accuracy(void) {
    NetworkPositionProvider provider(NULL);
    FakeCallbacks callbacks;
    provider.setCallback(&callbacks);

    NetworkPositionProviderTest::respond(provider, "{\"location\":{\"lat\":52.5,\"lng\":4.5}}");

    g_assert_cmpint(callbacks.calls, ==, 1);
    g_assert_cmpint(callbacks.lastError, ==, ERROR_NONE);
    g_assert_cmpfloat_with_epsilon(callbacks.last.getLatitude(), 52.5, 1e-9);
    g_assert_cmpfloat(callbacks.last.getHorizontalAccuracy(), ==, 0.0);
}

// A fix from the other server (the choice changed since) is not handed to a
// second client as if it were this one's. Without luna-prefs, as here, the
// choice is beaconDB.
static void test_fix_from_other_backend_not_reported(void) {
    NetworkPositionProvider provider(NULL);
    FakeCallbacks callbacks;
    provider.setCallback(&callbacks);
    NetworkPositionProviderTest::startRequest(provider);
    NetworkPositionProviderTest::setLastFix(provider, 48.8584, 2.2945, 25.0, 1700000000123LL);
    NetworkPositionProviderTest::setFixBackend(provider, NetworkLocationBackend::Google);

    provider.processRequest(positionRequest());

    g_assert_cmpint(callbacks.calls, ==, 0);
}


// What webos-telephonyd's getCellInfo hands over for the Zinwa Q25 on
// Vodafone NL over EDGE: the registered cell in geolocation-request form.
static const char kQ25Cell[] =
        "{\"cellTowers\":[{\"registered\":true,\"radioType\":\"gsm\","
        "\"mobileCountryCode\":204,\"mobileNetworkCode\":4,"
        "\"locationAreaCode\":201,\"cellId\":3498}]}";

static const char kOtherCell[] =
        "{\"cellTowers\":[{\"registered\":true,\"radioType\":\"lte\","
        "\"mobileCountryCode\":204,\"mobileNetworkCode\":4,"
        "\"locationAreaCode\":6699,\"cellId\":180154113}]}";

// The registered cell goes to the server as it came, once per cell: the
// same cell again is nothing new to ask about.
static void test_cell_query_from_telephony(void) {
    NetworkPositionProvider provider(NULL);
    jschema_ref schema = jschema_parse(j_cstr_to_buffer("{}"), DOMOPT_NOOPT, NULL);
    JSchemaInfo info;
    jschema_info_init(&info, schema, NULL, NULL);

    NetworkPositionProviderTest::cellData(provider, kQ25Cell);
    char *body = NetworkPositionProviderTest::cellQuery(provider);
    g_assert_nonnull(body);

    jvalue_ref parsed = jdom_parse(j_cstr_to_buffer(body), DOMOPT_NOOPT, &info);
    g_assert_true(jis_object(parsed));
    jvalue_ref towers = jobject_get(parsed, J_CSTR_TO_BUF("cellTowers"));
    g_assert_true(jis_array(towers));
    g_assert_cmpint(jarray_size(towers), ==, 1);
    jvalue_ref tower = jarray_get(towers, 0);
    int32_t value = 0;
    jnumber_get_i32(jobject_get(tower, J_CSTR_TO_BUF("cellId")), &value);
    g_assert_cmpint(value, ==, 3498);
    jnumber_get_i32(jobject_get(tower, J_CSTR_TO_BUF("mobileCountryCode")), &value);
    g_assert_cmpint(value, ==, 204);
    jnumber_get_i32(jobject_get(tower, J_CSTR_TO_BUF("locationAreaCode")), &value);
    g_assert_cmpint(value, ==, 201);
    raw_buffer radio = jstring_get(jobject_get(tower, J_CSTR_TO_BUF("radioType")));
    g_assert_cmpstr(radio.m_str, ==, "gsm");
    jstring_free_buffer(radio);
    j_release(&parsed);
    g_free(body);

    // the same cell again: nothing to post
    body = NetworkPositionProviderTest::cellQueryAfter(provider, kQ25Cell);
    g_assert_null(body);

    // a handover: the new cell
    body = NetworkPositionProviderTest::cellQueryAfter(provider, kOtherCell);
    g_assert_nonnull(body);
    g_assert_nonnull(strstr(body, "180154113"));
    g_free(body);

    // no cell: nothing
    body = NetworkPositionProviderTest::cellQueryAfter(provider, "{\"cellTowers\":[]}");
    g_assert_null(body);

    jschema_release(&schema);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    // As LocationService::init() does: responses are handed back to the
    // request manager, which needs its HTTP machinery running. Nothing is sent.
    NetworkRequestManager::getInstance()->init();
    g_test_add_func("/network/no_fix_yet_reports_nothing", test_no_fix_yet_reports_nothing);
    g_test_add_func("/network/last_fix_reported_with_its_time", test_last_fix_reported_with_its_time);
    g_test_add_func("/network/server_fix_keeps_its_time", test_server_fix_keeps_its_time);
    g_test_add_func("/network/confirmed_fix_is_refreshed", test_confirmed_fix_is_refreshed);
    g_test_add_func("/network/not_found_is_no_fix", test_not_found_is_no_fix);
    g_test_add_func("/network/reply_without_position_is_no_fix", test_reply_without_position_is_no_fix);
    g_test_add_func("/network/position_without_accuracy", test_position_without_accuracy);
    g_test_add_func("/network/fix_from_other_backend_not_reported", test_fix_from_other_backend_not_reported);
    g_test_add_func("/network/cell_query_from_telephony", test_cell_query_from_telephony);
    int result = g_test_run();
    NetworkRequestManager::getInstance()->deInit();
    return result;
}
