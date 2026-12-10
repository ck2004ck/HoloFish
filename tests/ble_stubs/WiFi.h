#pragma once
constexpr int WIFI_MODE_NULL=0;struct MockWifi{int getMode(){return 0;}};static MockWifi WiFi;
