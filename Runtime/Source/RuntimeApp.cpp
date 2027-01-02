#if BS_PLATFORM_WINDOWS && BS_DIST
#include <windows.h>

// Dist uses the WIN32 subsystem, which has no console and enters here instead of main().
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
#else
int main()
#endif
{
	return 0;
}
