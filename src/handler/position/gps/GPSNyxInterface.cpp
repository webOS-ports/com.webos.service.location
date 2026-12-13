// Copyright (c) 2020 LG Electronics, Inc.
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


#include <sys/time.h>
#include <time.h>
#include <GPSPositionProvider.h>
#include <MockLocation.h>
#include <XtraDownload.h>
#include <LastKnownPosition.h>


nyx_error_t GPSNyxInterface::initialize(void *instance) {
    int count;
    nyx_error_t rc;
    gpsProviderInstance = instance;
    GPSPositionProvider *gpsInstance =
            (GPSPositionProvider *) gpsProviderInstance;

    memset(&mPosition, 0, sizeof(nyx_gps_location_t));
    memset(&mSatellite, 0, sizeof(nyx_gps_sv_status_t));

    rc = nyx_device_open(NYX_DEVICE_GPS, gpsInstance->mGPSConf.mChipsetID,
                         &mNyxGpsSystem);
    if (NYX_ERROR_NONE != rc) {
        printf_error("failed to open nyx gps module: error = %d\n", rc);
        printf_debug("GPSPositionProvider exit\n");
        return rc;
    }
    // Register callbacks need to check about the instance.
    memset(&mGPSCallbacks, 0, sizeof(nyx_gps_callbacks_t));

    mGPSCallbacks.user_data = this;
    mGPSCallbacks.location_cb = gpsLocationCb;
    mGPSCallbacks.status_cb = gpsStatusCb;
    mGPSCallbacks.sv_status_cb = gpsSvStatusCb;
    mGPSCallbacks.nmea_cb = gpsNmeaCb;
    mGPSCallbacks.set_capabilities_cb = gpsSetCapabilitiesCb;
    mGPSCallbacks.acquire_wakelock_cb = gpsAcquireWakelockCb;
    mGPSCallbacks.release_wakelock_cb = gpsReleaseWakelockCb;
    mGPSCallbacks.request_utc_time_cb = gpsRequestUtcTimeCb;

    memset(&mXtraCallbacks, 0, sizeof(nyx_gps_xtra_callbacks_t));
    mXtraCallbacks.user_data = this;
    mXtraCallbacks.xtra_download_request_cb = gpsXtraDownloadRequestCb;

    memset(&mAGPSCallbacks, 0, sizeof(nyx_agps_callbacks_t));
    mAGPSCallbacks.user_data = this;
    mAGPSCallbacks.status_cb = agpsStatusCb;

    memset(&mGeofenceCallbacks, 0, sizeof(nyx_gps_geofence_callbacks_t));
    mGeofenceCallbacks.user_data = this;
    mGeofenceCallbacks.geofence_transition_cb = geofenceBreachCb;
    mGeofenceCallbacks.geofence_status_cb = geofenceStatusCb;
    mGeofenceCallbacks.geofence_add_cb = geofenceAddCb;
    mGeofenceCallbacks.geofence_remove_cb = geofenceRemoveCb;
    mGeofenceCallbacks.geofence_pause_cb = geofencePauseCb;
    mGeofenceCallbacks.geofence_resume_cb = geofenceResumeCb;

    rc = nyx_gps_init(mNyxGpsSystem, &mGPSCallbacks, &mXtraCallbacks,
                      &mAGPSCallbacks, nullptr, nullptr, &mGeofenceCallbacks);
    if (NYX_ERROR_NONE != rc) {
        printf_error("failed to initialize nyx gps module: error = %d\n", rc);
        printf_debug("GPSPositionProvider exit\n");
        return rc;
    }
    /*
     * Non-framework location notifications. Registered separately from
     * nyx_gps_init because they are not part of the GNSS position flow: they
     * report that something outside the platform asked where we are. Absent on
     * any HAL without IGnssVisibilityControl, which is every 1.x one, so
     * NYX_ERROR_NOT_IMPLEMENTED is an ordinary answer and not a failure.
     */
    memset(&mNfwCallbacks, 0, sizeof(nyx_gps_nfw_callbacks_t));
    mNfwCallbacks.user_data = this;
    mNfwCallbacks.nfw_notify_cb = nfwNotifyCb;

    if (NYX_ERROR_NONE != nyx_gps_set_nfw_callback(mNyxGpsSystem, &mNfwCallbacks))
        printf_info("non-framework location notifications unavailable\n");

    if (strcmp(gpsInstance->mGPSConf.mChipsetID, "Qcom") == 0) {
        mXtraClientCallbacks.user_data = this;
        /*
         * No function-pointer casts: calling through a pointer of a different
         * type is undefined behaviour, and the casts were hiding that these
         * callbacks silently ignored their user_data parameter.
         */
        mXtraClientCallbacks.xtra_client_data_cb = xtraDataCb;
        mXtraClientCallbacks.xtra_client_time_cb = xtraTimeCb;

        /* g_strlcpy: strncpy leaves the copy unterminated when the source
         * fills the field, and these urls come from a user-editable conf. */
        count = 0;
        g_strlcpy(mXtraConfig.xtra_server_url[count++],
               gpsInstance->mGPSConf.mXtraServer1, sizeof(mXtraConfig.xtra_server_url[0]));
        g_strlcpy(mXtraConfig.xtra_server_url[count++],
               gpsInstance->mGPSConf.mXtraServer2, sizeof(mXtraConfig.xtra_server_url[0]));
        g_strlcpy(mXtraConfig.xtra_server_url[count++],
               gpsInstance->mGPSConf.mXtraServer3, sizeof(mXtraConfig.xtra_server_url[0]));

        count = 0;
        g_strlcpy(mXtraConfig.sntp_server_url[count++],
               gpsInstance->mGPSConf.mNTPServer1, sizeof(mXtraConfig.sntp_server_url[0]));
        g_strlcpy(mXtraConfig.sntp_server_url[count++],
               gpsInstance->mGPSConf.mNTPServer2, sizeof(mXtraConfig.sntp_server_url[0]));
        g_strlcpy(mXtraConfig.sntp_server_url[count++],
               gpsInstance->mGPSConf.mNTPServer3, sizeof(mXtraConfig.sntp_server_url[0]));

        // test need to decide on UA string
        g_strlcpy(mXtraConfig.user_agent_string,
               "LE/1.2.3/OEM/Model/Board/Carrier", sizeof(mXtraConfig.user_agent_string));

        rc = nyx_gps_init_xtra_client(mNyxGpsSystem, &mXtraConfig,
                                      &mXtraClientCallbacks);
        if (NYX_ERROR_NONE != rc) {
            printf_warning("failed to initialize xtra: error = %d\n", rc);
            // use default xtra mechanism
            mXtraDefault = true;
        }
    }
    return rc;

}

void GPSNyxInterface::deInitialize() {
    nyx_gps_cleanup(mNyxGpsSystem);
    nyx_gps_stop_xtra_client(mNyxGpsSystem);
    nyx_device_close(mNyxGpsSystem);
    printf_debug("closed nyx gps module\n");
}

nyx_error_t GPSNyxInterface::startGPS() {
    /*
     * Give the engine a time estimate before starting it.
     *
     * This cannot wait for gpsRequestUtcTimeCb: that is only called by a HAL
     * advertising ON_DEMAND_TIME, and neither device tested here does - sargo
     * reports capabilities 99 and mindphone 1991, and bit 0x10 is clear in
     * both. So nothing ever asked, nothing was ever injected, and getGpsDebugData
     * showed both engines still holding their 2017 build-default time estimate
     * while doing a full cold search on every fix attempt.
     */
    injectSystemTime();

    nyx_error_t rc = nyx_gps_start(mNyxGpsSystem);

    if (rc == NYX_ERROR_NONE)
        injectLastKnownPosition();

    return rc;
}

nyx_error_t GPSNyxInterface::stopGPS() {
    return nyx_gps_stop(mNyxGpsSystem);
}

nyx_error_t GPSNyxInterface::setPositionMode(nyx_gps_position_mode_t mode,
                                             nyx_gps_position_recurrence_t recurrence, uint32_t min_interval,
                                             uint32_t preferred_accuracy, uint32_t preferred_time) {
    return nyx_gps_set_position_mode(mNyxGpsSystem, mode, recurrence,
                                     min_interval, 0, 0);

}

nyx_error_t GPSNyxInterface::setServerInfo(nyx_agps_type_t type,
                                           const char *hostname, int port) {
    return nyx_gps_set_server(mNyxGpsSystem, type, hostname, port);
}

nyx_error_t GPSNyxInterface::dataConnectionOpen(NetworkInfo *networkInfo) {
    return nyx_gps_data_conn_open(mNyxGpsSystem,
                                  NYX_AGPS_TYPE_SUPL, networkInfo->apn.c_str(), networkInfo->bearerType);
}

nyx_error_t GPSNyxInterface::dataConnectionClosed(nyx_agps_type_t agpsType) {
    return nyx_gps_data_conn_closed(mNyxGpsSystem, agpsType);
}

nyx_error_t GPSNyxInterface::dataConnectionFailed(nyx_agps_type_t agpsType) {
    return nyx_gps_data_conn_failed(mNyxGpsSystem, agpsType);
}

nyx_error_t GPSNyxInterface::injectExtraData(XtraData *xtraData) {
    return nyx_gps_inject_xtra_data(mNyxGpsSystem,
                                    (char *) (xtraData->data.c_str()), xtraData->data.size());
}

nyx_error_t GPSNyxInterface::injectExtraTime(XtraTime *timeInfo) {
    mDownloadNtpDataStatus = IDLE;
    return nyx_gps_inject_time(mNyxGpsSystem, timeInfo->utcTime,
                               timeInfo->timeReference, timeInfo->uncertainty);
}

nyx_error_t GPSNyxInterface::injectExtraTime(int64_t utcTime,
                                             int64_t timeReference, int uncertainty) {
    mDownloadNtpDataStatus = IDLE;
    return nyx_gps_inject_time(mNyxGpsSystem, utcTime, timeReference,
                               uncertainty);
}

nyx_error_t GPSNyxInterface::injectLocation(double latitude, double longitude,
                                            float uncertainty_m) {
    return nyx_gps_inject_location(mNyxGpsSystem, latitude, longitude, uncertainty_m);
}

/*
 * Give the engine the last position the service knew as a coarse reference,
 * as Android does with the fused provider's last location.
 *
 * Without one the engine searches every satellite at every Doppler offset: on
 * the Zinwa Q25 nothing was tracked for the first 45 to 90 seconds even with
 * valid ephemeris and the time injected, and requests with a 30 second
 * response timeout failed although the fix followed a minute later. The stock
 * Android 15 Mind One, the same MT6789 GNSS, had its first fix in 44 seconds
 * at the same window with Google's location injected.
 */
void GPSNyxInterface::injectLastKnownPosition() {
    StoredFix gpsFix = read_stored_fix(LOCATION_DB_PREF_PATH_GPS);
    StoredFix networkFix = read_stored_fix(LOCATION_DB_PREF_PATH_NETWORK);
    const StoredFix *fix = freshest_fix(gpsFix, networkFix);
    double latitude = 0;
    double longitude = 0;
    float uncertainty = 0;

    if (!fix || !aiding_from_fix(*fix, current_time_ms(), &latitude, &longitude, &uncertainty)) {
        printf_info("no recent position to give the gps engine\n");
        return;
    }

    if (NYX_ERROR_NONE != injectLocation(latitude, longitude, uncertainty))
        printf_warning("failed to inject the last known position\n");
    else
        printf_info("injected the last %s position, uncertainty %.0f m, as coarse aiding\n",
                    fix == &gpsFix ? "gps" : "network", (double) uncertainty);
}

nyx_error_t GPSNyxInterface::injectExtraCommand(char *command) {
    return nyx_gps_inject_extra_cmd(mNyxGpsSystem, command, strlen(command));
}

nyx_error_t GPSNyxInterface::updateNetworkAvailablity(
        NetworkInfo *networkInfo) {
    return nyx_gps_update_network_availability(mNyxGpsSystem,
                                               networkInfo->available, networkInfo->apn.c_str());
}

nyx_error_t GPSNyxInterface::updateNetworkState(bool connected, int type,
                                                bool roaming) {
    return nyx_gps_update_network_state(mNyxGpsSystem, connected ? 1 : 0, type,
                                        roaming ? 1 : 0, nullptr);
}

nyx_error_t GPSNyxInterface::getDebugData(char *dest, size_t destLen) {
    if (nullptr == mNyxGpsSystem || nullptr == dest || 0 == destLen)
        return NYX_ERROR_INVALID_VALUE;

    return nyx_gps_get_debug_data(mNyxGpsSystem, dest, destLen);
}

nyx_error_t GPSNyxInterface::deleteAidingData() {
    return nyx_gps_delete_aiding_data(mNyxGpsSystem, NYX_GPS_DELETE_ALL);
}

void GPSNyxInterface::agpsStatusCb(nyx_agps_status_t *status, void *user_data) {
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface *) user_data;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    printf_debug("enter agpsStatusCb\n");

    if (!providerInstance) {
        printf_warning("Invalid input parameters\n");
        return;
    }

    printf_debug("agpsStatusCb called %d\n", status->status);

    pthread_mutex_lock(&providerInstance->mGPSThreadMutex);


        if (NYX_AGPS_REQUEST_DATA_CONN == status->status) {
            providerInstance->mGPSThreadAction = ACTION_OPEN_ATL;
            pthread_cond_signal(&providerInstance->mGPSThreadCond);
        } else if (NYX_AGPS_RELEASE_DATA_CONN == status->status) {
            providerInstance->mGPSThreadAction = ACTION_CLOSE_ATL;
            pthread_cond_signal(&providerInstance->mGPSThreadCond);
        }



    pthread_mutex_unlock(&providerInstance->mGPSThreadMutex);

    switch (status->status) {
        case NYX_AGPS_REQUEST_DATA_CONN:
            printf_info("NYX_AGPS_REQUEST_DATA_CONN\n");
            break;

        case NYX_AGPS_RELEASE_DATA_CONN:
            printf_info("NYX_AGPS_RELEASE_DATA_CONN\n");
            break;

        case NYX_AGPS_DATA_CONNECTED:
            printf_info("NYX_AGPS_DATA_CONNECTED\n");
            break;

        case NYX_AGPS_DATA_CONN_DONE:
            printf_info("NYX_AGPS_DATA_CONN_DONE\n");
            break;

        case NYX_AGPS_DATA_CONN_FAILED:
            printf_info("NYX_AGPS_DATA_CONN_FAILED\n");
            break;
        default:
            printf_info("UNKNOWN AGPS State\n");
            break;

    }
}

void GPSNyxInterface::gpsLocationCb(nyx_gps_location_t *positiondata, void *user_data) {
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface *) user_data;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    printf_debug("enter gpsLocationCb\n");

    if (!providerInstance || !positiondata) {
        printf_warning("Invalid input parameters\n");
        return;
    }

    if (providerInstance->mCEPLogEnable) {
        GEOCoordinates measured = {positiondata->latitude,
                                   positiondata->longitude};
        loc_geometry_rtcep_update(&providerInstance->mCEPCalculator, &measured);
    }

    // Set the accuracy to detailed
    providerInstance->gpsAccuracySetDetails(positiondata->accuracy, positiondata->vertical_accuracy);

    memcpy(&gpsNyxInterface->mPosition, positiondata,
           sizeof(nyx_gps_location_t));

    {
        double hor_acc = DEFAULT_VALUE;
        double vert_acc = INVALID_PARAM;

        providerInstance->gpsAccuracyGetDetails(&hor_acc, &vert_acc);

        if (false == providerInstance->mTTFFState)
           {
            struct timeval tv;
            gettimeofday(&tv, (struct timezone *) NULL);
            providerInstance->mLastFixTime = tv.tv_sec * 1000LL + tv.tv_usec / 1000;
            providerInstance->mTTFFState = true;
        }


        set_store_position(positiondata->timestamp, positiondata->latitude,
                           positiondata->longitude, positiondata->altitude,
                           positiondata->speed, positiondata->bearing, hor_acc, vert_acc,
                           LOCATION_DB_PREF_PATH_GPS);

        GeoLocation geoLocation(positiondata->latitude,
                positiondata->longitude, positiondata->altitude, hor_acc,
                positiondata->timestamp, positiondata->bearing, -1,
                positiondata->speed, vert_acc);
        if (providerInstance->mAPIProgressFlag & LOCATION_UPDATES_ON)
            providerInstance->getCallback()->getLocationUpdateCb(geoLocation,
                ERROR_NONE, HandlerTypes::HANDLER_GPS);
    }
}

void GPSNyxInterface::gpsStatusCb(nyx_gps_status_t *gps_status, void *user_data) {
    printf_debug("enter gpsStatusCb...\n");

    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface *) user_data;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;
    GPSStatus status;

    if (!providerInstance || !gps_status) {
        printf_warning("Invalid input parameters\n");
        return;
    }

    printf_debug("gpsStatusCb called %d\n", gps_status->status);

    status = providerInstance->mGPSStatus;

    switch (gps_status->status) {
        case NYX_GPS_STATUS_NONE:
            printf_info("GPS STATUS NONE\n");
            break;

        case NYX_GPS_STATUS_SESSION_BEGIN:
            printf_info("GPS STATUS SESSION BEGIN\n");
            break;

        case NYX_GPS_STATUS_SESSION_END:
            printf_info("GPS STATUS SESSION END\n");
            break;

        case NYX_GPS_STATUS_ENGINE_ON:
            printf_info("GPS STATUS ENGINE ON\n");
            status = GPS_STATUS_AVAILABLE;
            break;

        case NYX_GPS_STATUS_ENGINE_OFF:
            printf_info("GPS STATUS ENGINE OFF\n");
            status = GPS_STATUS_UNAVAILABLE;
            break;

        default:
            printf_info("GPS STATUS NONE\n");
            break;
    }

    if (providerInstance->mGPSStatus != status) {
        providerInstance->mGPSStatus = status;
        providerInstance->getCallback()->getGpsStatusCb(status);
    }
}

void GPSNyxInterface::gpsSvStatusCb(nyx_gps_sv_status_t *sat_data, void *user_data) {
    printf_debug("enter gpsSvStatusCb...\n");

    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface*) user_data;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    if (!providerInstance || !sat_data) {
        printf_warning("Invalid input parameters\n");
        return;
    }

    memcpy(&gpsNyxInterface->mSatellite, sat_data, sizeof(nyx_gps_sv_status_t));

    {
        int index = DEFAULT_VALUE;
        int num_svs = sat_data->num_svs;
        Satellite *sat = NULL;

        /*
         * num_svs comes from the GNSS HAL and indexes the fixed-size sv_list
         * array; a misbehaving HAL must not walk us past it.
         */
        if (num_svs < 0)
            num_svs = 0;
        else if (num_svs > NYX_GPS_MAX_SVS)
            num_svs = NYX_GPS_MAX_SVS;

        sat = satellite_create(num_svs);

        if (!sat) {
            printf_warning("failed to allocate satellite data\n");
            return;
        }

        LS_LOG_DEBUG(" number of satellite %d : \n", num_svs);

        for (index = DEFAULT_VALUE; index < num_svs; index++) {
            bool used = FALSE;
            bool hasephemeris = FALSE;
            bool hasalmanac = FALSE;

            gint prn = (gint)sat_data->sv_list[index].prn;
            gdouble snr = (gdouble)sat_data->sv_list[index].snr;
            gdouble elev = (gdouble)sat_data->sv_list[index].elevation;
            gdouble azim = (gdouble)sat_data->sv_list[index].azimuth;

            /*
             * The per-satellite masks are 32 bits wide and indexed by PRN;
             * shifting by prn-1 for a PRN outside [1, 32] (GLONASS/BeiDou ids
             * go far higher) was undefined behaviour.  Satellites beyond the
             * mask's reach simply report no flags.
             */
            if (prn >= 1 && prn <= 32) {
                guint32 bit = 1u << (prn - 1);

                used = (sat_data->used_in_fix_mask & bit) ? TRUE : FALSE;
                hasephemeris = (sat_data->ephemeris_mask & bit) ? TRUE : FALSE;
                hasalmanac = (sat_data->almanac_mask & bit) ? TRUE : FALSE;
            }

            set_satellite_details(sat, index, snr, prn, elev, azim, used,
                    hasalmanac, hasephemeris);
        }

        //call satellite cb
        if (num_svs > DEFAULT_VALUE) {
            if (providerInstance->mAPIProgressFlag & SATELLITE_GET_DATA_ON)
                providerInstance->getCallback()->getGpsSatelliteDataCb(sat);
        }

        satellite_free(sat);
    }
}

void GPSNyxInterface::nfwNotifyCb(nyx_gps_nfw_notification_t *notification,
                                  void *user_data) {
    GPSNyxInterface *self = (GPSNyxInterface *) user_data;

    if (nullptr == notification || nullptr == self)
        return;

    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) self->gpsProviderInstance;

    if (nullptr == providerInstance || nullptr == providerInstance->getCallback())
        return;

    providerInstance->getCallback()->nfwNotifyCb(notification);
}

void GPSNyxInterface::gpsNmeaCb(int64_t timestamp, const char *nmea, int length, void *user_data) {
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface *) user_data;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;
    printf_debug("enter gpsNmeaCb\n");

    if (!providerInstance || !nmea) {
        printf_warning("Invalid input parameters\n");
        return;
    }

    if (providerInstance->mNMEALogEnable)
        loc_logger_feed_data(&providerInstance->mNMEALogger, (char *) nmea,
                             length);

    if (providerInstance->mAPIProgressFlag & NMEA_GET_DATA_ON)
        providerInstance->getCallback()->getNmeaDataCb(timestamp, (char*) nmea, length);
}

void GPSNyxInterface::gpsSetCapabilitiesCb(uint32_t capabilities, void *user_data) {
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface *) user_data;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    printf_debug("enter gpsSetCapabilitiesCb\n");
    printf_debug("Capabilities: 0x%x\n", capabilities);

    providerInstance->mGEngineCapabilities = capabilities;
}

void GPSNyxInterface::gpsAcquireWakelockCb(void *user_data) {
    printf_debug("enter gpsAcquireWakelockCb\n");
}

void GPSNyxInterface::gpsReleaseWakelockCb(void *user_data) {
    printf_debug("enter gpsReleaseWakelockCb\n");
}

/*
 * Time older than this is taken to mean the clock has never been set, and is
 * not worth injecting - a wrong time is worse for the engine than none.
 * 2020-01-01 00:00:00 UTC.
 */
#define GPS_PLAUSIBLE_TIME_MS 1577836800000LL

/*
 * How far off the system clock might be. NTP-synced it is milliseconds; freshly
 * restored from the RTC it can be seconds. Claim a second so the engine treats
 * it as coarse aiding rather than as a precise reference.
 */
#define GPS_SYSTEM_TIME_UNCERTAINTY_MS 1000

void GPSNyxInterface::injectSystemTime() {
    struct timeval tv;
    struct timespec ts;
    int64_t utcTime;
    int64_t timeReference = 0;

    if (0 != gettimeofday(&tv, nullptr))
        return;

    utcTime = (int64_t) tv.tv_sec * 1000LL + tv.tv_usec / 1000;

    if (utcTime < GPS_PLAUSIBLE_TIME_MS) {
        printf_warning("system clock not set, not injecting time\n");
        return;
    }

    /*
     * timeReference is the monotonic timestamp at which utcTime was read, so
     * the engine can age the estimate. CLOCK_BOOTTIME matches what Android
     * passes here because it keeps counting across suspend.
     */
    if (0 == clock_gettime(CLOCK_BOOTTIME, &ts))
        timeReference = (int64_t) ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;

    if (NYX_ERROR_NONE != injectExtraTime(utcTime, timeReference,
                                          GPS_SYSTEM_TIME_UNCERTAINTY_MS))
        printf_warning("failed to inject system time\n");
    else
        printf_info("injected system time %lld as coarse aiding\n",
                    (long long) utcTime);
}

void GPSNyxInterface::gpsRequestUtcTimeCb(void *user_data) {
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface *) user_data;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;
    printf_debug("enter gpsRequestUtcTimeCb\n");

    /*
     * Answer immediately from the system clock. The engine asked because it has
     * no time of its own, and without one it cannot do anything but a full cold
     * search - the debug data shows it sitting at its 2017 build default. The
     * NTP paths below refine this, but neither is available everywhere: the
     * built-in client is only set up when the XTRA client fails to initialise,
     * and nyx_gps_download_ntp_time needs a module that implements it, which
     * the hybris GPS module does not. Before this, that combination meant no
     * time was ever injected at all.
     */
    gpsNyxInterface->injectSystemTime();

    if (DOWNLOADING == gpsNyxInterface->mDownloadNtpDataStatus)
        return;

    if (gpsNyxInterface->mXtraDefault) {
        gpsNyxInterface->mDownloadNtpDataStatus = DOWNLOADING;
        gpsNyxInterface->client.start(&providerInstance->mGPSConf, gpsNyxInterface);

    } else {
        gpsNyxInterface->mDownloadNtpDataStatus = DOWNLOADING;

        if (NYX_ERROR_NONE != nyx_gps_download_ntp_time(gpsNyxInterface->mNyxGpsSystem))
            printf_warning("failed to request downloading ntp time\n");
    }
}

bool GPSNyxInterface::askModuleForXtra(void *ctx) {
    GPSNyxInterface *gpsNyxInterface = static_cast<GPSNyxInterface *>(ctx);
    nyx_error_t rc = nyx_gps_download_xtra_data(gpsNyxInterface->mNyxGpsSystem);

    if (NYX_ERROR_NONE != rc) {
        printf_info("gps module cannot download xtra (error = %d), downloading it here\n", rc);
        return false;
    }
    return true;
}

void GPSNyxInterface::startXtraDownloadThread(GPSNyxInterface *gpsNyxInterface) {
    GPSPositionProvider *providerInstance =
            static_cast<GPSPositionProvider *>(gpsNyxInterface->gpsProviderInstance);
    GError *error = nullptr;

    /*
     * Marked before the thread exists, so a second request arriving before
     * the thread has run does not start a second download.
     */
    providerInstance->mDownloadXtraDataStatus = DOWNLOADING;

    GThread *downloadThread = g_thread_try_new("download xtra", xtraDataDownloadThread,
                                               gpsNyxInterface, &error);
    if (!downloadThread) {
        printf_warning("failed to create xtra download thread: %s\n",
                       error ? error->message : "unknown error");
        g_clear_error(&error);
        providerInstance->mDownloadXtraDataStatus = IDLE;
        return;
    }
    g_thread_unref(downloadThread);
}

void GPSNyxInterface::gpsXtraDownloadRequestCb(void *user_data) {
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface *) user_data;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    printf_debug("enter gpsXtraDownloadRequestCb\n");

    switch (routeXtraRequest(DOWNLOADING == providerInstance->mDownloadXtraDataStatus,
                             gpsNyxInterface->mXtraDefault,
                             askModuleForXtra, gpsNyxInterface)) {
    case XtraFetcher::NONE:
        break;
    case XtraFetcher::MODULE:
        providerInstance->mDownloadXtraDataStatus = DOWNLOADING;
        break;
    case XtraFetcher::SERVICE:
        startXtraDownloadThread(gpsNyxInterface);
        break;
    }
}

bool GPSNyxInterface::geofenceRemove(int32_t geofenceId) {
    if (NYX_ERROR_NONE
        != nyx_gps_remove_geofence_area(mNyxGpsSystem, geofenceId))
        return false;

    return true;
}

bool GPSNyxInterface::geofencePause(int32_t geofenceId, GError **error) {
    if (NYX_ERROR_NONE != nyx_gps_pause_geofence(mNyxGpsSystem, geofenceId))
        return false;

    return true;
}

bool GPSNyxInterface::geofenceResume(int32_t geofenceId,
                                     int32_t monitorTransition, GError **error) {
    if (NYX_ERROR_NONE
        != nyx_gps_resume_geofence(mNyxGpsSystem, geofenceId,
                                   NYX_GEOFENCER_ENTERED | NYX_GEOFENCER_EXITED
                                   | NYX_GEOFENCER_UNCERTAIN))
        return false;

    return true;
}

bool GPSNyxInterface::geofenceAdd(int32_t geofenceId, double latitude,
                                  double longitude, double radius) {
    printf_info("geofenceAdd = %d\n", geofenceId);

    if (NYX_ERROR_NONE
        != nyx_gps_add_geofence_area(mNyxGpsSystem, geofenceId, latitude,
                                     longitude, radius, NYX_GEOFENCER_UNCERTAIN,
                                     NYX_GEOFENCER_ENTERED | NYX_GEOFENCER_EXITED
                                     | NYX_GEOFENCER_UNCERTAIN, 60000, 0))
        return false;

    return true;
}

/*The callback called twhen there is a transition to report for the specific geofence*/
void GPSNyxInterface::geofenceBreachCb(int32_t geofenceId,nyx_gps_location_t *location,
                                             int32_t transition, int64_t timestamp,
                                             void *userData)
{
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface*) userData;
    GPSPositionProvider *providerInstance =(GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;
    int whichWay = 0;

    printf_debug("enter geofenceBreachCb\n");

    if (!providerInstance) {
        printf_warning("Invalid input parameters\n");
        return;
    }

    switch (transition) {
        case NYX_GEOFENCER_ENTERED:
            printf_info("GPS GEOFENCE ENTERED\n");
            whichWay = 0;
            break;
        case NYX_GEOFENCER_EXITED:
            printf_info("GPS GEOFENCE EXITED\n");
            whichWay = 1;
            break;
        case NYX_GEOFENCER_UNCERTAIN:
            printf_info("GPS GEOFENCE UNCERTAIN\n");
            whichWay = 2;
            break;
        default:
            printf_warning("unknown transition\n");
            break;
    }
    if (providerInstance->getCallback())
        providerInstance->getCallback()->geofenceBreachCb(geofenceId, whichWay, timestamp, location->latitude, location->longitude, userData);
}

/*The callback called to notify the success or failure of the status call*/
void GPSNyxInterface::geofenceStatusCb(int32_t status,nyx_gps_location_t *last_location, void *userData)
{
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface*) userData;
    GPSPositionProvider *providerInstance = (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    LS_LOG_DEBUG("enter geofenceStatusCb\n");

    if (!providerInstance) {
        LS_LOG_DEBUG("Invalid input parameters\n");
        return;
    }

    LS_LOG_DEBUG("geofenceStatusCb emitting\n %d", status);

    providerInstance->mGeofenceStatus = status;
}

/*The callback called to notify the success or failure of the add call*/
void GPSNyxInterface::geofenceAddCb(int32_t geofenceId, int32_t status,void *userData)
{
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface*) userData;
    GPSPositionProvider *providerInstance =(GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;
    LS_LOG_DEBUG("enter geofenceAddCb\n");

    if (!providerInstance) {
        LS_LOG_DEBUG("Invalid input parameters\n");
        return;
    }

    LS_LOG_DEBUG("geofenceAddCb emitting %d\n", geofenceId);

    if (providerInstance->getCallback()) {
         providerInstance->getCallback()->geofenceAddCb(geofenceId, status, userData);
    }
}

/*The callback called to notify the success or failure of the remove call*/
void GPSNyxInterface::geofenceRemoveCb (int32_t geofenceId, int32_t status, void *userData)
{
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface*) userData;
    GPSPositionProvider *providerInstance =(GPSPositionProvider *)gpsNyxInterface->gpsProviderInstance;

    LS_LOG_DEBUG("enter geofenceRemoveCb\n");

    if (!providerInstance) {
        LS_LOG_DEBUG("Invalid input parameters\n");
        return;
    }

    if (providerInstance->getCallback())
        providerInstance->getCallback()->geofenceRemoveCb(geofenceId, status, userData);
}

/*The callback called to notify the success or failure of the pause call*/
void GPSNyxInterface::geofencePauseCb(int32_t geofenceId, int32_t status,void *userData)
{
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface*) userData;
    GPSPositionProvider *providerInstance = (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    LS_LOG_DEBUG("enter geofencePauseCb\n");

    if (!providerInstance) {
        LS_LOG_DEBUG("Invalid input parameters\n");
        return;
    }

    LS_LOG_DEBUG("geofencePauseCb emitting\n");
}

/*The callback called to notify the success or failure of the resume call*/
void GPSNyxInterface::geofenceResumeCb(int32_t geofenceId, int32_t status,void *userData)
{
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface*) userData;
    GPSPositionProvider *providerInstance = (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    LS_LOG_DEBUG("enter geofenceResumeCb\n");

    if (!providerInstance) {
        printf_warning("Invalid input parameters\n");
        return;
    }

    printf_debug("geofenceResumeCb emitting\n");
}

void GPSNyxInterface::xtraDataCb(char *data, int length, void *user_data) {
    GPSPositionProvider *gpsService = GPSPositionProvider::getInstance();

    printf_debug("enter xtraDataCb\n");

    pthread_mutex_lock(&gpsService->mGPSThreadMutex);

    /*
     * Xtra assistance data is binary.  Assigning the bare pointer scanned for
     * a NUL, which both truncated the blob at the first zero byte and read
     * past its end when it contained none.  Copy exactly length bytes.
     */
    if (data != nullptr && length > 0) {
        gpsService->mXtraData.data.assign(data, (size_t) length);
    }

    gpsService->mGPSThreadAction = ACTION_XTRA_DATA;

    // Signal data to gps_thread that data is ready
    pthread_cond_signal(&gpsService->mGPSThreadCond);

    pthread_mutex_unlock(&gpsService->mGPSThreadMutex);
}

void GPSNyxInterface::xtraTimeCb(int64_t utcTime, int64_t timeReference,
                                 int uncertainty, void *user_data) {
    GPSPositionProvider *gpsService = GPSPositionProvider::getInstance();

    printf_debug("enter xtraTimeCb\n");

    pthread_mutex_lock(&gpsService->mGPSThreadMutex);

    gpsService->mXtraTime.utcTime = utcTime;
    gpsService->mXtraTime.timeReference = timeReference;
    gpsService->mXtraTime.uncertainty = uncertainty;

    gpsService->mGPSThreadAction = ACTION_XTRA_TIME;

    // Signal data to gps_thread that data is ready
    pthread_cond_signal(&gpsService->mGPSThreadCond);
    pthread_mutex_unlock(&gpsService->mGPSThreadMutex);
}

gpointer GPSNyxInterface::xtraDataDownloadThread(gpointer arg) {
    int count = 0;
    char *xtraservers[3];
    const char *ACCEPT =
            "Accept:, application/vnd.wap.mms-message, application/vnd.wap.sic";
    const char *XWAP_PROFILE =
            "x-wap-profile: http://www.openmobilealliance.org/tech/profiles/UAPROF/ccppschema-20021212#";
    const char *headers[2];
    GPSNyxInterface *gpsNyxInterface = (GPSNyxInterface *) arg;
    GPSPositionProvider *providerInstance =
            (GPSPositionProvider *) gpsNyxInterface->gpsProviderInstance;

    /* Perform the request, res will get the return code */
    xtraservers[count++] = providerInstance->mGPSConf.mXtraServer1;

    xtraservers[count++] = providerInstance->mGPSConf.mXtraServer2;

    xtraservers[count++] = providerInstance->mGPSConf.mXtraServer3;

    providerInstance->mDownloadXtraDataStatus = DOWNLOADING;

    headers[0] = ACCEPT;
    headers[1] = XWAP_PROFILE;

    if (!providerInstance->mHttpReqTask) {
        providerInstance->mHttpReqTask = loc_http_task_create(headers, 2);
        if (providerInstance->mHttpReqTask)
            providerInstance->mHttpReqTask->responseData = nullptr;
    }

    if (fetchXtraData(&providerInstance->mHttpReqTask, xtraservers, count)) {
        if (NYX_ERROR_NONE
            != nyx_gps_inject_xtra_data(gpsNyxInterface->mNyxGpsSystem,
                                        providerInstance->mHttpReqTask->responseData,
                                        providerInstance->mHttpReqTask->responseSize))
            printf_warning("failed to inject xtra data\n");

        g_free(providerInstance->mHttpReqTask->responseData);
        providerInstance->mHttpReqTask->responseData = nullptr;
    } else {
        printf_warning("no xtra server answered, nothing to inject\n");
    }

    providerInstance->mDownloadXtraDataStatus = IDLE;
    return nullptr;
}

void GPSNyxInterface::onRequestCompleted(NtpErrors error, const NTPData *data) {

    if(error==NtpErrors::NONE && data!= nullptr)
    if (injectExtraTime(
            data->getNtpTime(),
            data->getNtpTimeReference(),
            data->getRoundTripTime()) != NYX_ERROR_NONE)
        printf_warning("failed to inject time\n");
    mDownloadNtpDataStatus = IDLE;

}
