// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "WebKitApi.h"

#include <windows.h>
#include <string>

// "Save a report about this tab": what every thread of the tab's page
// process and of WebKit's GPU process is doing right now (their call
// stacks), for freezes and stutters. With WebKit's debugging symbols
// (downloaded once per WebKit build from the release it came from) the
// functions have names. The report and a small dump of the page process go
// to <data>\reports, and Explorer opens there.
namespace tabreport {

void save(WKPageRef page, const std::wstring& title, const std::wstring& url, HWND owner);

} // namespace tabreport
