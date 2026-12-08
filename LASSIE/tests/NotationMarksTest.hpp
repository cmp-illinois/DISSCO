#ifndef NOTATIONMARKSTEST_HPP
#define NOTATIONMARKSTEST_HPP

// Checks the score marks LASSIE offers: the Note page shows one checkbox per
// mark in DISSCO::NotationMarks, in its order, and keeps what is checked.
// Needs DISSCO_TEST_PROJECT (a project with a Note object that has accent
// and staccato checked). Returns 0 if every check passed.
int runNotationMarksTest();

#endif // NOTATIONMARKSTEST_HPP
