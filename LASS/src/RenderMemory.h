/**
 * @file RenderMemory.h
 * How many sounds a Score keeps in memory at once, how much memory they need,
 * and whether this computer has that much free. -- Tony Chai, 2026
 */
#ifndef __RENDER_MEMORY_H
#define __RENDER_MEMORY_H

#include <cstdint>
#include <deque>
#include <string>

namespace render_memory {

/**
*	How many threads render when the project asks for this many. While sounds
*	render on a GPU there are twice as many (see Score's constructor), but one
*	thread stays one.
**/
int threadsRunning(int projectThreads, bool gpu);

/**
*	How many sounds can be rendering or waiting for their turn to be mixed
*	at the same time. Every thread needs a place, plus some for finished
*	sounds that wait for a longer one before them.
**/
int places(int threads);

/**
*	The most memory, in bytes, that sounds can need at once with this many
*	threads. Sounds are rendered and mixed in order, so the ones in memory are
*	always neighbours: at most places(threads) of them, of which `threads` are
*	still rendering and need more than a finished one.
*	\param sampleCounts The lengths of the latest sounds, in samples
*	\param amplitudeTracks Whether each track also stores its amplitude
**/
std::uint64_t bytesNeeded(const std::deque<std::uint64_t>& sampleCounts,
                          int threads, int channels, bool amplitudeTracks);

/**
*	Memory that programs can still use without swapping, in bytes; 0 if the
*	system doesn't say.
**/
std::uint64_t bytesAvailable();

/**
*	The warning for a piece whose latest sounds may not fit in `available`
*	bytes next to the mixed piece (`pieceBytes`), or an empty string if they
*	fit or `available` is 0 (unknown). It suggests a thread count that fits.
*	`projectThreads` and the suggestion are the project's Number of Threads;
*	the memory is that of all threads running (see threadsRunning).
**/
std::string warning(const std::deque<std::uint64_t>& sampleCounts,
                    int projectThreads, int channels, bool amplitudeTracks,
                    std::uint64_t pieceBytes, std::uint64_t available,
                    bool gpu = false);

} // namespace render_memory

#endif //__RENDER_MEMORY_H
