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

#include "RenderRandom.h"

#include <atomic>
#include <chrono>

// The clock alone isn't enough: two sounds can start within one clock tick.
std::uint64_t RenderRandom::unseeded()
{
	static const std::uint64_t start = static_cast<std::uint64_t>(
	    std::chrono::system_clock::now().time_since_epoch().count());
	static std::atomic<std::uint64_t> calls{0};
	return derive(start, calls++);
}
