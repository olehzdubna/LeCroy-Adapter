// The brightness and contrast of the screen, in the gamma table of the AI-64's display output
#ifndef GAMMA_H
#define GAMMA_H

// Both in %; 100 and 50 are the picture as drawn. The brightness is white's, the contrast bends the curve below it, from the
// square root at 0 to the square at 100: above 50 what is drawn dark gets darker, below it lighter, and black stays black.
// The backlight stays as it is. False: no such table here (a window on a desktop).
bool screenGamma(int brightness, int contrast);

#endif
