// A one-screen XBE for testing the launcher: it writes D:\launched.txt (D: is the folder it was started from) and waits.
// tools/test-xemu.sh pulls the marker back out of the HDD image, which proves DukeDash really started it.
#include <hal/debug.h>
#include <hal/video.h>
#include <windows.h>

#include <stdio.h>

int main(void)
{
	FILE* f = fopen("D:\\launched.txt", "wb");
	if (f) {
		fprintf(f, "launched\n");
		fclose(f);
	}
	XVideoSetMode(640, 480, 32, REFRESH_DEFAULT);
	debugPrint("Launch Test started by DukeDash.\n");
	for (;;)
		Sleep(1000);
	return 0;
}
