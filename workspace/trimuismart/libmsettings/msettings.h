// msettings: volume, brightness and audio output settings (libmsettings.so).

#ifndef MSETTINGS_H
#define MSETTINGS_H

#include <stdint.h>

void InitSettings(void);
void QuitSettings(void);

int32_t GetBrightness(void);
int32_t GetVolume(void);

void SetRawBrightness(int32_t value);
void SetRawVolume(int32_t value);

void SetBrightness(int32_t value);
void SetVolume(int32_t value);

int32_t GetHDMI(void);

int32_t GetMute(void);

#endif
