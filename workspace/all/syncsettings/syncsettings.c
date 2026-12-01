// syncsettings: applies the saved volume and brightness again, after a
// program that changed them outside msettings has quit.

#include <stdio.h>
#include <unistd.h>

#include <msettings.h>

int main(void)
{
    InitSettings();

    (void) sleep(1);
    SetVolume(GetVolume());
    SetBrightness(GetBrightness());
    return 0;
}
