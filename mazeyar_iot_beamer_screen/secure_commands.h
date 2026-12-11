#pragma once
#include <Arduino.h>
#include <EEPROM.h>
#include <AES.h>
#include <GCM.h>
#if __has_include("secret.h")
#include "secret.h"
#else
#define SECRET_CONFIGURED 0
const uint8_t SECRET_KEY[16] = {0};
#endif

// V1: ! + hex(12-byte IV | 9-byte ciphertext | 16-byte tag) + newline.
// Plaintext: big-endian uint64 counter followed by one command byte.
// V2 adds a big-endian uint16 value after the command. V1 remains supported so
// existing controllers keep working. State responses are public, but every
// command (including a state query) is authenticated and replay-protected.
static const byte V1_FRAME_BYTES = 37, V2_FRAME_BYTES = 39, MAX_FRAME_BYTES = V2_FRAME_BYTES;
static const byte SLOTS = 32, RECORD_BYTES = 10;
static byte frame[MAX_FRAME_BYTES], frameIndex = 0, highNibble = 0;
static bool frameActive = false, halfByte = false, storageFailed = false;
static uint64_t lastSequence = 0;
static unsigned long frameStarted = 0;
static GCM<AESSmall128> cipher;

static byte recordChecksum(const byte *p) {
  byte c = 0x6d; for (byte i = 0; i < 8; ++i) { c = (c << 1) | (c >> 7); c ^= p[i]; } return c;
}
static void loadSequence() {
  bool anyDirty = false, found = false;
  for (byte slot = 0; slot < SLOTS; ++slot) {
    int base = slot * RECORD_BYTES; byte data[8];
    byte marker = EEPROM.read(base);
    if (marker != 0xff) anyDirty = true;
    for (byte i = 0; i < 8; ++i) { data[i] = EEPROM.read(base + 1 + i); if (data[i] != 0xff) anyDirty = true; }
    byte crc = EEPROM.read(base + 9); if (crc != 0xff) anyDirty = true;
    if (marker != 0xa5 || crc != recordChecksum(data)) continue;
    uint64_t n = 0; for (byte i = 0; i < 8; ++i) n = (n << 8) | data[i];
    if (!found || n > lastSequence) lastSequence = n;
    found = true;
  }
  if (anyDirty && !found) storageFailed = true;
}
static bool saveSequence(uint64_t n) {
  // Reuse the slot after the record with the largest accepted sequence.
  byte latest = SLOTS - 1; uint64_t largest = 0;
  for (byte slot = 0; slot < SLOTS; ++slot) {
    int b = slot * RECORD_BYTES; byte d[8]; for (byte i=0;i<8;i++) d[i]=EEPROM.read(b+1+i);
    if (EEPROM.read(b)==0xa5 && EEPROM.read(b+9)==recordChecksum(d)) {
      uint64_t value=0; for (byte i=0;i<8;i++) value=(value<<8)|d[i];
      if (value >= largest) { largest=value; latest=slot; }
    }
  }
  int base = ((latest + 1) % SLOTS) * RECORD_BYTES;
  byte data[8]; for (byte i=0;i<8;i++) data[7-i] = (byte)(n >> (8*i));
  EEPROM.update(base, 0); // invalidate before overwriting
  for (byte i=0;i<8;i++) EEPROM.update(base+1+i, data[i]);
  EEPROM.update(base+9, recordChecksum(data)); EEPROM.update(base, 0xa5);
  for (byte i=0;i<8;i++) if (EEPROM.read(base+1+i)!=data[i]) return false;
  return EEPROM.read(base)==0xa5 && EEPROM.read(base+9)==recordChecksum(data);
}
static int nibble(char c) { if (c >= '0' && c <= '9') return c-'0'; if(c >= 'a' && c <= 'f') return c-'a'+10; if(c >= 'A' && c <= 'F') return c-'A'+10; return -1; }
static bool supportedSecureCommand(char command, bool hasValue) {
  if (hasValue) return command == 'm' || command == 'd' || command == 't';
  return command=='h' || command=='e' || command=='r' || command=='s' || command=='c' ||
         command=='1' || command=='2' || command=='3' || command=='p' || command=='q' || command=='k';
}
// Returns true only after a fully authenticated command is available.
static bool consumeSecureCommand(char c, char &command, uint16_t &value, bool &hasValue) {
  if (frameActive && millis()-frameStarted > 5000) frameActive=false;
  if (c == '!') { frameActive=true; frameIndex=0; halfByte=false; frameStarted=millis(); return false; }
  if (!frameActive) return false;
  if (c == '\n') {
    frameActive=false;
    hasValue = frameIndex == V2_FRAME_BYTES;
    if (halfByte || (frameIndex != V1_FRAME_BYTES && !hasValue) || !SECRET_CONFIGURED || storageFailed) return false;
    byte plain[11]; byte plainBytes = hasValue ? 11 : 9;
    if (!cipher.setKey(SECRET_KEY, 16) || !cipher.setIV(frame, 12)) return 0;
    cipher.decrypt(plain, frame+12, plainBytes);
    bool authentic = cipher.checkTag(frame+12+plainBytes, 16); cipher.clear();
    if (!authentic) return false;
    uint64_t sequence=0; for(byte i=0;i<8;i++) sequence=(sequence<<8)|plain[i];
    command=plain[8]; value=hasValue ? ((uint16_t)plain[9]<<8 | plain[10]) : 0;
    if (sequence<=lastSequence || !supportedSecureCommand(command, hasValue)) return false;
    if (!saveSequence(sequence)) { storageFailed=true; return false; }
    lastSequence=sequence; return true;
  }
  int n=nibble(c); if (n<0 || frameIndex>=MAX_FRAME_BYTES) { frameActive=false; return false; }
  if (!halfByte) { highNibble=n; halfByte=true; } else { frame[frameIndex++]=(highNibble<<4)|n; halfByte=false; }
  return false;
}
