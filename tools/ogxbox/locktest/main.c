// An XBE for tools/ogxbox/test-locks.sh: two threads and one of a lower priority take the same locks, malloc's and an SRW
// lock, for 20 seconds. Were the lower one left waiting for the processor with a lock the others spin on, all would stop
// for good. Each second's counts go to D:\locks.txt, then PASS or FAIL, and the console turns off.
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

#include <stdio.h>
#include <stdlib.h>

static volatile LONG counts[3];
static SRWLOCK lock = SRWLOCK_INIT;

static DWORD WINAPI Work(LPVOID which)
{
	const int n = (int)which;
	if (n == 2)
		KeSetBasePriorityThread(KeGetCurrentThread(), -1);
	for (unsigned i = 0;; i++) {
		// Large enough that malloc asks the kernel for the memory, and gives it back, with its lock held.
		volatile char* p = malloc(400 * 1024);
		if (p)
			p[0] = 1;
		free((void*)p);
		AcquireSRWLockExclusive(&lock);
		for (volatile int k = 0; k < 2000; k++)
			;
		ReleaseSRWLockExclusive(&lock);
		counts[n]++;
		// As threads that wait for the screen or the network do: the lower one gets the processor now and then.
		if (n != 2 && i % 8 == (unsigned)n)
			Sleep(1);
	}
	return 0;
}

int main(void)
{
	// Nothing below may take malloc's lock.
	HANDLE file = CreateFileA("D:\\locks.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	char line[128];
	DWORD written;
	LONG before[3] = { 0, 0, 0 };
	int stalled = 0;
	KeSetBasePriorityThread(KeGetCurrentThread(), 2);
	for (int n = 0; n < 3; n++)
		CreateThread(NULL, 0, Work, (LPVOID)n, 0, NULL);
	for (int second = 1; second <= 20 && stalled < 3; second++) {
		Sleep(1000);
		LONG now[3] = { counts[0], counts[1], counts[2] };
		stalled = now[0] == before[0] || now[1] == before[1] || now[2] == before[2] ? stalled + 1 : 0;
		int length = snprintf(line, sizeof line, "%d s: %ld %ld, lower %ld\r\n", second, now[0] - before[0], now[1] - before[1],
			now[2] - before[2]);
		WriteFile(file, line, length, &written, NULL);
		for (int n = 0; n < 3; n++)
			before[n] = now[n];
	}
	int length = snprintf(line, sizeof line, "%s\r\n", stalled < 3 ? "PASS" : "FAIL: threads stopped");
	WriteFile(file, line, length, &written, NULL);
	CloseHandle(file);
	HalInitiateShutdown();
	for (;;)
		Sleep(1000);
}
