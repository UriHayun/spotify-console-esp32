#pragma once

#include <WiFiClientSecure.h>

namespace Net {

bool configure_tls(WiFiClientSecure &client);
bool sync_device_ntp();

}  // namespace Net
