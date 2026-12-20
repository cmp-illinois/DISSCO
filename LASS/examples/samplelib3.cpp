#include "LASS.h"

/**
*    This sample file loads and displays a library of previously
*    created Envelopes, see samplelib1.cpp.
*    Note: a valid library with the file name "library1" needs 
*    to exist in order to use this program.
**/ 

int main (int argc, const char * argv[]) {

  EnvelopeLibrary envlib;
  int number_of_envelopes;

  // loadLibrary returns the number of Envelopes in the library
  // LASS takes file names as char*, which a string literal can't be in
  // C++ (MSVC refuses it, GCC warns), so the name is a char array.
  // -- Tony Chai, 2026
  char libraryFile[] = "library1";
  number_of_envelopes = envlib.loadLibrary(libraryFile);

  cout << "Library entries (-1 = ERROR): " << number_of_envelopes << "\n";

  // display library entries
  if (number_of_envelopes != -1)
    for (int loop = 1; loop < (number_of_envelopes + 1); loop++)
      {
	cout << "Envelope #" << loop << ":\n";
	envlib.showEnvelope (loop);
      }
}
