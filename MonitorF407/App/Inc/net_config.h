#pragma once
#ifdef LOCAL_CLOUD
#include "net_local.h"
#else
#define CLOUD_ENABLED 0
#define WIFI_SSID ""
#define WIFI_PASSWORD ""
#define ONENET_HOST ""
#define ONENET_PORT 1883U
#define ONENET_PID ""
#define ONENET_DNAME ""
#define ONENET_TOKEN ""
#define ONENET_TOPIC "$sys/" ONENET_PID "/" ONENET_DNAME "/thing/property/post"
#endif
