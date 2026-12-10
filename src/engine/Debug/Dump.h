#pragma once
#include <Windows.h>

namespace DawnEngine {

class Dump {
public:
	static void Install();
	static void Uninstall();

private:
	static LONG WINAPI ExportDump(EXCEPTION_POINTERS* exception);
};
} // namespace DawnEngine
