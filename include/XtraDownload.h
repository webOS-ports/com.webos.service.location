// Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
//
// SPDX-License-Identifier: Apache-2.0

#ifndef XTRADOWNLOAD_H_
#define XTRADOWNLOAD_H_

#include <loc_http.h>

// Tries each server once, in order, until one answers a complete 200 with a
// body. On true (*task)->responseData and responseSize hold that body; on
// false there is no body left in the task, and nothing to inject.
bool fetchXtraData(HttpReqTask **task, char *const *servers, int count);

// Who answers the GNSS HAL's request for XTRA data.
enum class XtraFetcher {
    NONE,     // a download is already running: drop the request
    MODULE,   // the GPS module took it
    SERVICE   // the service downloads it itself
};

// Routes one XTRA request. While a download is running nothing new starts.
// When the service has no XTRA client (serviceFetches), it downloads the data
// itself. Otherwise the GPS module is asked first, through askModule; a
// module that cannot fetch XTRA data, such as the hybris one, which can only
// inject it, leaves the download to the service instead of dropping it.
XtraFetcher routeXtraRequest(bool alreadyDownloading, bool serviceFetches,
                             bool (*askModule)(void *ctx), void *ctx);

#endif /* XTRADOWNLOAD_H_ */
