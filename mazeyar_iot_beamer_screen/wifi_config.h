#pragma once

#include <stdint.h>

struct SavedWifi {
  uint32_t version;
  char ssid[33];
  char password[64];
};
