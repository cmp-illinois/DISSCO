#ifndef DETUNESOUNDONLYTEST_HPP
#define DETUNESOUNDONLYTEST_HPP

// Checks that DETUNE can only be applied to whole sounds (Prof. Tipei's
// decision, 2026-12-01): LASSIE offers only SOUND for it, switches a DETUNE
// saved as PARTIAL to SOUND when its window is saved, and reports one left as
// PARTIAL in the Modifier Usage check. Every other modifier keeps PARTIAL.
// Returns 0 if every check passed. -- Tony Chai, 2026
int runDetuneSoundOnlyTest();

#endif // DETUNESOUNDONLYTEST_HPP
