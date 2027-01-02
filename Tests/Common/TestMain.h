#pragma once

#include "Common/TestCommandLine.h"

namespace Banal::Testing
{

	// Runs a test executable: engine flags first, then doctest with the remaining arguments.
	// Returns 0 when every executed test passed, 1 on any failure and 2 on a bad command line.
	int RunTests(TestBinary binary, int argc, const char* const* argv);

}
