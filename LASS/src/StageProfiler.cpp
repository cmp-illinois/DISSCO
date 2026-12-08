/*
LASS (additive sound synthesis library)
Copyright (C) 2005  Sever Tipei (s-tipei@uiuc.edu)

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/

//----------------------------------------------------------------------------//
//
//	StageProfiler.cpp
//
//----------------------------------------------------------------------------//

#include "StageProfiler.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

namespace StageProfiler {
namespace {

const char* const kNames[STAGE_COUNT] = {
    "compose",          "loudness",      "partials",       "sound filter",
    "sound reverb",     "sound spatialize", "score mix",   "finish rendering",
    "score reverb",     "clipping",      "write file",
};

std::atomic<long long> g_nanoseconds[STAGE_COUNT];
std::atomic<long long> g_calls[STAGE_COUNT];

const char* setting()
{
	static const char* value = [] {
		const char* env = std::getenv("DISSCO_PROFILE");
		return (env && *env && std::strcmp(env, "0") != 0) ? env : nullptr;
	}();
	return value;
}

} // namespace

bool enabled()
{
	return setting() != nullptr;
}

void add(Stage stage, std::chrono::steady_clock::duration elapsed)
{
	g_nanoseconds[stage] +=
	    std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
	g_calls[stage] += 1;
}

void report()
{
	if (!enabled())
		return;

	std::fprintf(stderr, "\nDISSCO_PROFILE: seconds per stage (render-thread stages "
	                     "are summed over threads)\n");
	for (int s = 0; s < STAGE_COUNT; s++) {
		const long long calls = g_calls[s].load();
		if (calls == 0)
			continue;
		std::fprintf(stderr, "  %-17s %10.3f s  (%lld)\n", kNames[s],
		             g_nanoseconds[s].load() / 1e9, calls);
	}

	// DISSCO_PROFILE=<path>.json also writes the numbers as JSON.
	const std::string target = setting();
	const std::string suffix = ".json";
	if (target.size() > suffix.size() &&
	    target.compare(target.size() - suffix.size(), suffix.size(), suffix) == 0) {
		std::ofstream out(target);
		out << "{\n  \"stages\": {";
		bool first = true;
		for (int s = 0; s < STAGE_COUNT; s++) {
			out << (first ? "\n" : ",\n") << "    \"" << kNames[s] << "\": {\"seconds\": "
			    << g_nanoseconds[s].load() / 1e9 << ", \"calls\": " << g_calls[s].load() << "}";
			first = false;
		}
		out << "\n  }\n}\n";
		if (!out)
			std::fprintf(stderr, "DISSCO_PROFILE: could not write %s\n", target.c_str());
	}
}

} // namespace StageProfiler
